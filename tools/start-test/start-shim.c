/* Preloaded into an app by vibeos-start-test: writes to $VIBEOS_START_REPORT how many seconds after the program's
 * exec its GtkApplication ran ("run"), its first window was mapped ("map") and that window drew its first frame
 * ("frame"); in a player that uses libmpv, when the film had played 3 s ("play3", looked at every 100 ms) and the
 * sound output mpv had then ("ao": pipewire, null…).
 *
 * With the frame, how much of the time up to it the main thread spent waiting ("waited"): neither running nor ready
 * to run, so asleep in a poll, a D-Bus reply, a lock or a read. That is what a start held up by something that does
 * not answer adds, whatever the processor: on an emulated one (qemu-user) the start itself takes many times longer,
 * but the waits do not. It counts from when the program's libraries are loaded (this one's constructor): what the
 * loader waits for is the disk's, not the app's, and on a machine busy with a build it is seconds ("loaded": that
 * wait, reported apart).
 *
 * With $VIBEOS_START_TEXTS (seconds), that long after the exec every text the app has laid out by then ("text …":
 * each one given to Pango, so the labels' and those the app draws itself), for what it says by then (half a second
 * after the first window is mapped, if that is later); and with $VIBEOS_START_SHOT (a path) too, the first window
 * as it is drawn then, as a PNG: what it says, and whether it fits, in the language the app runs in. With
 * $VIBEOS_START_SIZE (360x760) the windows open at that size instead of the test display's.
 *
 * Built with: cc -O2 -shared -fPIC -o start-shim.so start-shim.c $(pkg-config --cflags --libs gtk4) -ldl */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <gtk/gtk.h>
#include <pango/pango.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* /proc/self/stat's 22nd field is when the process started, in clock ticks after boot, which CLOCK_BOOTTIME counts
 * from too */
static double
since_exec (void)
{
  char buf[2048];
  FILE *f = fopen ("/proc/self/stat", "r");
  size_t n = f ? fread (buf, 1, sizeof buf - 1, f) : 0;
  if (f)
    fclose (f);
  buf[n] = '\0';
  char *p = strrchr (buf, ')');
  if (!p)
    return -1;
  unsigned long long start = 0;
  /* the fields after the command's ")" start at the 3rd, each after a space */
  for (int field = 3; p && field <= 22; field++)
    p = strchr (p + 1, ' ');
  if (!p || sscanf (p + 1, "%llu", &start) != 1)
    return -1;
  struct timespec now;
  clock_gettime (CLOCK_BOOTTIME, &now);
  return now.tv_sec + now.tv_nsec / 1e9 - (double) start / sysconf (_SC_CLK_TCK);
}

/* a number for the report: with a point, whatever the app's locale makes of printf's (it has set it by then) */
static const char *
num (char *buf, double value)
{
  return g_ascii_formatd (buf, G_ASCII_DTOSTR_BUF_SIZE, "%.3f", value);
}

static void
report (const char *what)
{
  const char *path = g_getenv ("VIBEOS_START_REPORT");
  FILE *f = path ? fopen (path, "a") : NULL;
  char n[G_ASCII_DTOSTR_BUF_SIZE];

  if (!f)
    return;
  fprintf (f, "%s %s\n", what, num (n, since_exec ()));
  fclose (f);
}

/* the seconds the calling thread has been asleep since the exec: the time since then, less its time on a processor
 * and its time waiting for one (the first two fields of /proc/thread-self/schedstat, in ns); FALSE without schedstat.
 * The exec's time is in clock ticks, so this is a hundredth or so below 0 right after it. */
static gboolean
waited (double *seconds)
{
  unsigned long long on_cpu = 0, queued = 0;
  FILE *f = fopen ("/proc/thread-self/schedstat", "r");
  int n = f ? fscanf (f, "%llu %llu", &on_cpu, &queued) : 0;
  if (f)
    fclose (f);
  if (n != 2)
    return FALSE;
  *seconds = since_exec () - (on_cpu + queued) / 1e9;
  return TRUE;
}

/* what the main thread had waited by the time the libraries were loaded */
static double loaded_waited;
static gboolean loaded_known;

__attribute__ ((constructor)) static void
on_loaded (void)
{
  loaded_known = waited (&loaded_waited);
}

static void
report_waited (void)
{
  const char *path = g_getenv ("VIBEOS_START_REPORT");
  FILE *f;
  double now;

  if (!path || !waited (&now) || !(f = fopen (path, "a")))
    return;
  char a[G_ASCII_DTOSTR_BUF_SIZE], b[G_ASCII_DTOSTR_BUF_SIZE];

  if (loaded_known)
    fprintf (f, "loaded %s\nwaited %s\n", num (a, loaded_waited), num (b, now - loaded_waited));
  else
    fprintf (f, "waited %s\n", num (a, now));
  fclose (f);
}

/* every text given to Pango, once each: what the app has shown, or made ready to show */
static GMutex texts_lock;
static GHashTable *texts;

static void
keep_text (const char *text, int length)
{
  if (!text || !g_getenv ("VIBEOS_START_TEXTS"))
    return;
  g_autofree char *copy = length < 0 ? g_strdup (text) : g_strndup (text, length);
  if (!*g_strstrip (g_strdelimit (copy, "\n\r\t", ' ')) || !g_utf8_validate (copy, -1, NULL))
    return;
  g_mutex_lock (&texts_lock);
  if (!texts)
    texts = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  g_hash_table_add (texts, g_steal_pointer (&copy));
  g_mutex_unlock (&texts_lock);
}

void
pango_layout_set_text (PangoLayout *layout, const char *text, int length)
{
  static void (*set_text) (PangoLayout *, const char *, int);
  if (!set_text)
    set_text = dlsym (RTLD_NEXT, "pango_layout_set_text");
  keep_text (text, length);
  set_text (layout, text, length);
}

void
pango_layout_set_markup (PangoLayout *layout, const char *markup, int length)
{
  static void (*set_markup) (PangoLayout *, const char *, int);
  g_autofree char *text = NULL;
  if (!set_markup)
    set_markup = dlsym (RTLD_NEXT, "pango_layout_set_markup");
  if (markup && pango_parse_markup (markup, length, 0, NULL, &text, NULL, NULL))
    keep_text (text, -1);
  set_markup (layout, markup, length);
}

/* With $VIBEOS_START_SIZE (WIDTHxHEIGHT), every window's default size is that: a phone's on a test display, whose one
 * monitor (Broadway's, 1024x768) the windows would otherwise open at */
void
gtk_window_set_default_size (GtkWindow *window, int width, int height)
{
  static void (*set_size) (GtkWindow *, int, int);
  const char *size = g_getenv ("VIBEOS_START_SIZE");
  int w, h;

  if (!set_size)
    set_size = dlsym (RTLD_NEXT, "gtk_window_set_default_size");
  if (size && sscanf (size, "%dx%d", &w, &h) == 2 && w > 0 && h > 0)
    width = w, height = h;
  set_size (window, width, height);
}

/* the first window, for $VIBEOS_START_SHOT */
static GtkWidget *first_window;

static void
save_shot (void)
{
  const char *path = g_getenv ("VIBEOS_START_SHOT");
  int width, height;
  GskRenderer *renderer;
  GtkSnapshot *snapshot;
  g_autoptr (GdkPaintable) paintable = NULL;
  g_autoptr (GskRenderNode) node = NULL;
  g_autoptr (GdkTexture) texture = NULL;

  if (!path || !*path || !first_window || !gtk_widget_get_mapped (first_window))
    return;
  width = gtk_widget_get_width (first_window);
  height = gtk_widget_get_height (first_window);
  renderer = gtk_native_get_renderer (GTK_NATIVE (first_window));
  if (width <= 0 || height <= 0 || !renderer)
    return;
  paintable = gtk_widget_paintable_new (first_window);
  snapshot = gtk_snapshot_new ();
  gdk_paintable_snapshot (paintable, snapshot, width, height);
  node = gtk_snapshot_free_to_node (snapshot);
  if (!node)
    return;
  texture = gsk_renderer_render_texture (renderer, node, &GRAPHENE_RECT_INIT (0, 0, width, height));
  if (texture)
    gdk_texture_save_to_png (texture, path);
}

static gboolean
report_texts (gpointer data)
{
  const char *path = g_getenv ("VIBEOS_START_REPORT");
  FILE *f = path ? fopen (path, "a") : NULL;
  GHashTableIter iter;
  gpointer text;
  save_shot ();
  if (!f)
    return G_SOURCE_REMOVE;
  g_mutex_lock (&texts_lock);
  if (texts)
    {
      g_hash_table_iter_init (&iter, texts);
      while (g_hash_table_iter_next (&iter, &text, NULL))
        fprintf (f, "text %s\n", (const char *) text);
    }
  g_mutex_unlock (&texts_lock);
  {
    char n[G_ASCII_DTOSTR_BUF_SIZE];

    fprintf (f, "texts %s\n", num (n, since_exec ()));
  }
  fclose (f);
  return G_SOURCE_REMOVE;
}

typedef struct mpv_handle mpv_handle;

static gboolean
watch_play (gpointer data)
{
  int (*get) (mpv_handle *, const char *, int, void *) = dlsym (RTLD_DEFAULT, "mpv_get_property");
  char *(*get_string) (mpv_handle *, const char *) = dlsym (RTLD_DEFAULT, "mpv_get_property_string");
  double pos = 0;
  /* 5: MPV_FORMAT_DOUBLE */
  if (!get || get (data, "time-pos", 5, &pos) < 0 || pos < 3)
    return G_SOURCE_CONTINUE;
  report ("play3");
  char *ao = get_string ? get_string (data, "current-ao") : NULL;
  const char *path = g_getenv ("VIBEOS_START_REPORT");
  FILE *f = path ? fopen (path, "a") : NULL;
  if (f) {
    fprintf (f, "ao %s\n", ao ? ao : "none");
    fclose (f);
  }
  return G_SOURCE_REMOVE;
}

mpv_handle *
mpv_create (void)
{
  mpv_handle *(*create) (void) = dlsym (RTLD_NEXT, "mpv_create");
  mpv_handle *handle = create ();
  if (handle)
    g_timeout_add (100, watch_play, handle);
  return handle;
}

static gboolean
on_tick (GtkWidget *window, GdkFrameClock *clock, gpointer data)
{
  report ("frame");
  report_waited ();
  return G_SOURCE_REMOVE;
}

static void
on_map (GtkWidget *window, gpointer data)
{
  const char *texts = g_getenv ("VIBEOS_START_TEXTS");
  report ("map");
  if (texts && g_ascii_strtod (texts, NULL) > 0)
    g_timeout_add ((guint) (MAX (0.5, g_ascii_strtod (texts, NULL) - since_exec ()) * 1000), report_texts, NULL);
}

static void
on_window_added (GtkApplication *app, GtkWindow *window, gpointer data)
{
  static gboolean seen;
  if (seen)
    return;
  seen = TRUE;
  g_set_weak_pointer (&first_window, GTK_WIDGET (window));
  g_signal_connect (window, "map", G_CALLBACK (on_map), NULL);
  gtk_widget_add_tick_callback (GTK_WIDGET (window), on_tick, NULL, NULL);
}

int
g_application_run (GApplication *app, int argc, char **argv)
{
  int (*run) (GApplication *, int, char **) = dlsym (RTLD_NEXT, "g_application_run");
  report ("run");
  if (GTK_IS_APPLICATION (app))
    g_signal_connect (app, "window-added", G_CALLBACK (on_window_added), NULL);
  return run (app, argc, argv);
}
