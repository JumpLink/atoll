/* An app following the theme at once, on a display (test-live-theme.sh: a headless weston of the test's own), as
 * Settings' Wallpaper and style changes it: a new seed, then dark, then High contrast. Each time, without anything of
 * the app's own running, the new primary is
 *   - what a widget that draws itself with vibeos_color () draws (it is drawn again),
 *   - the colour of libvibeos's own styles (.vibeos-text-button),
 *   - the colour and the fill of the app's own stylesheet, which names @vibeos_primary (as every app's does),
 * and an app that keeps a colour of its own gets VibeosTheme::changed once to read it again. The pixels are the
 * window's, rendered by its own renderer. Then a font picked (vibeos.Interface font), and back to the system's: it
 * comes first in libvibeos's styles and in the app's own sans-serif ones, monospaced text keeps its font, and what the
 * app lays out itself with vibeos_font_families () is drawn again in it, with VibeosText::changed. */
#include "vibeos.h"

static int draws;
static int changes;
static GdkRGBA kept;
static const char *drawn_families;

static void
draw (GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data)
{
  GdkRGBA c = vibeos_color (VIBEOS_PRIMARY);

  gdk_cairo_set_source_rgba (cr, &c);
  cairo_paint (cr);
  /* the families its text would be laid out in */
  drawn_families = vibeos_font_families ("VibeOS Roboto");
  draws++;
}

static void
on_text_changed (VibeosText *text, int *count)
{
  (*count)++;
}

/* the font families `widget`'s text is set in, as its style gives them */
static const char *
families (GtkWidget *widget)
{
  return pango_font_description_get_family (pango_context_get_font_description (gtk_widget_get_pango_context (widget)));
}

static void
on_changed (VibeosTheme *theme, gpointer data)
{
  kept = vibeos_color (VIBEOS_PRIMARY);
  changes++;
}

static guint32
hex (const GdkRGBA *c)
{
  return (guint32) (c->red * 255 + 0.5) << 16 | (guint32) (c->green * 255 + 0.5) << 8 | (guint32) (c->blue * 255 + 0.5);
}

/* the colour at the middle of `widget`, as its window's renderer draws it */
static guint32
pixel (GtkWidget *widget)
{
  int w = gtk_widget_get_width (widget), h = gtk_widget_get_height (widget);
  g_autoptr (GdkPaintable) paintable = gtk_widget_paintable_new (widget);
  GtkSnapshot *snapshot = gtk_snapshot_new ();
  g_autoptr (GskRenderNode) node = NULL;
  g_autoptr (GdkTexture) texture = NULL;
  g_autofree guchar *data = NULL;
  const guchar *p;

  g_assert_cmpint (w, >, 4);
  g_assert_cmpint (h, >, 4);
  gdk_paintable_snapshot (paintable, snapshot, w, h);
  node = gtk_snapshot_free_to_node (snapshot);
  g_assert_nonnull (node);
  texture = gsk_renderer_render_texture (gtk_native_get_renderer (gtk_widget_get_native (widget)), node,
                                         &GRAPHENE_RECT_INIT (0, 0, w, h));
  w = gdk_texture_get_width (texture);
  h = gdk_texture_get_height (texture);
  data = g_malloc (w * h * 4);
  gdk_texture_download (texture, data, w * 4);
  /* cairo's ARGB32 in the machine's order: B, G, R, A on a little-endian one */
  p = data + (h / 2) * w * 4 + (w / 2) * 4;
  return G_BYTE_ORDER == G_LITTLE_ENDIAN ? (guint32) p[2] << 16 | p[1] << 8 | p[0]
                                         : (guint32) p[1] << 16 | p[2] << 8 | p[3];
}

static void
settle (void)
{
  while (g_main_context_iteration (NULL, FALSE))
    ;
}

/* the main loop run until `cond` holds, at most 10 s */
static gboolean
until (gboolean (*cond) (gpointer), gpointer data)
{
  gint64 end = g_get_monotonic_time () + 10 * G_USEC_PER_SEC;

  while (!cond (data) && g_get_monotonic_time () < end)
    g_main_context_iteration (NULL, TRUE);
  return cond (data);
}

static gboolean
drawn_since (gpointer data)
{
  return draws > GPOINTER_TO_INT (data);
}

typedef struct {
  GtkWidget *area, *library, *app_text, *app_fill, *app_mono;
} Widgets;

/* everything shows `want`, the theme's primary */
static void
assert_primary (Widgets *w, guint32 want, const char *what)
{
  GdkRGBA c;

  g_test_message ("%s: the primary is #%06x", what, want);
  g_assert_cmphex (hex ((GdkRGBA[]) { vibeos_color (VIBEOS_PRIMARY) }), ==, want);
  g_assert_cmphex (pixel (w->area), ==, want);
  gtk_widget_get_color (w->library, &c);
  g_assert_cmphex (hex (&c), ==, want);
  gtk_widget_get_color (w->app_text, &c);
  g_assert_cmphex (hex (&c), ==, want);
  g_assert_cmphex (pixel (w->app_fill), ==, want);
  g_assert_cmphex (hex (&kept), ==, want);
}

/* one change of the settings, then everything in its new primary, drawn again, with one VibeosTheme::changed */
static guint32
change (Widgets *w, guint32 before, GSettings *settings, const char *key, GVariant *value)
{
  int drawn = draws, changed = changes;
  guint32 after;

  g_settings_set_value (settings, key, value);
  g_assert_true (until (drawn_since, GINT_TO_POINTER (drawn)));
  settle ();
  g_assert_cmpint (changes, ==, changed + 1);
  after = hex ((GdkRGBA[]) { vibeos_color (VIBEOS_PRIMARY) });
  g_assert_cmphex (after, !=, before);
  assert_primary (w, after, key);
  return after;
}

static void
test_live (void)
{
  g_autoptr (GSettings) theme = g_settings_new ("vibeos.Theme");
  g_autoptr (GSettings) interface = g_settings_new ("org.gnome.desktop.interface");
  g_autoptr (GSettings) a11y = g_settings_new ("org.gnome.desktop.a11y.interface");
  g_autoptr (GSettings) fonts = g_settings_new ("vibeos.Interface");
  GtkWidget *window, *box;
  Widgets w;
  guint32 primary;

  g_settings_set_string (interface, "color-scheme", "default");
  vibeos_init ();
  g_signal_connect (vibeos_theme_get_default (), "changed", G_CALLBACK (on_changed), NULL);
  kept = vibeos_color (VIBEOS_PRIMARY);

  /* the app's own stylesheet, as an app adds it: the theme's colours by name */
  vibeos_css_load_string (".app-text { color: @vibeos_primary; font-family: \"VibeOS Roboto\", Roboto, sans-serif; }\n"
                          ".app-fill { background-color: @vibeos_primary; }\n"
                          ".app-mono { font-family: \"Droid Sans Mono\", monospace; }\n",
                          GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);

  window = gtk_window_new ();
  gtk_widget_add_css_class (window, "vibeos");
  gtk_window_set_default_size (GTK_WINDOW (window), 300, 400);
  box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  w.area = gtk_drawing_area_new ();
  gtk_widget_set_size_request (w.area, 100, 100);
  gtk_drawing_area_set_draw_func (GTK_DRAWING_AREA (w.area), draw, NULL, NULL);
  gtk_box_append (GTK_BOX (box), w.area);
  w.library = gtk_label_new ("Delete");
  gtk_widget_add_css_class (w.library, "vibeos-text-button");
  gtk_box_append (GTK_BOX (box), w.library);
  w.app_text = gtk_label_new ("Text");
  gtk_widget_add_css_class (w.app_text, "app-text");
  gtk_box_append (GTK_BOX (box), w.app_text);
  w.app_fill = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_set_size_request (w.app_fill, 100, 100);
  gtk_widget_add_css_class (w.app_fill, "app-fill");
  gtk_box_append (GTK_BOX (box), w.app_fill);
  w.app_mono = gtk_label_new ("0123");
  gtk_widget_add_css_class (w.app_mono, "app-mono");
  gtk_box_append (GTK_BOX (box), w.app_mono);
  gtk_window_set_child (GTK_WINDOW (window), box);
  gtk_window_present (GTK_WINDOW (window));
  g_assert_true (until (drawn_since, GINT_TO_POINTER (0)));
  settle ();

  /* the default seed's, light */
  primary = hex ((GdkRGBA[]) { vibeos_color (VIBEOS_PRIMARY) });
  g_assert_cmphex (primary, ==, 0x1c6872);
  assert_primary (&w, primary, "the start");

  /* a preset picked (Settings: the seed); then dark; then High contrast over it */
  primary = change (&w, primary, theme, "seed", g_variant_new_uint32 (0xe62d42));
  primary = change (&w, primary, interface, "color-scheme", g_variant_new_string ("prefer-dark"));
  primary = change (&w, primary, a11y, "high-contrast", g_variant_new_boolean (TRUE));

  /* what the shell's colours are stored in changes nothing the apps draw: no signal, nothing drawn again */
  {
    int changed = changes;

    g_settings_set_value (theme, "applied", g_variant_new ("(usdb)", 0xe62d42, "tonal-spot", 0.0, FALSE));
    settle ();
    g_assert_cmpint (changes, ==, changed);
  }

  /* the font picked, then the system's again */
  {
    int drawn = draws, text_changes = 0;

    g_assert_true (g_str_has_prefix (families (w.library), "VibeOS Roboto"));
    g_assert_true (g_str_has_prefix (families (w.app_text), "VibeOS Roboto"));
    g_assert_cmpstr (drawn_families, ==, "VibeOS Roboto");
    g_signal_connect (vibeos_text_get_default (), "changed", G_CALLBACK (on_text_changed), &text_changes);
    g_settings_set_string (fonts, "font", "DejaVu Serif");
    g_assert_true (until (drawn_since, GINT_TO_POINTER (drawn)));
    settle ();
    g_assert_cmpint (text_changes, ==, 1);
    g_test_message ("the font picked: %s; %s; %s", families (w.library), families (w.app_text), families (w.app_mono));
    g_assert_true (g_str_has_prefix (families (w.library), "DejaVu Serif,VibeOS Roboto"));
    g_assert_true (g_str_has_prefix (families (w.app_text), "DejaVu Serif,VibeOS Roboto"));
    g_assert_cmpstr (families (w.app_mono), ==, "Droid Sans Mono,monospace");
    g_assert_cmpstr (drawn_families, ==, "DejaVu Serif, VibeOS Roboto");
    /* the colours stay */
    assert_primary (&w, primary, "the font picked");

    drawn = draws;
    g_settings_set_string (fonts, "font", "system");
    g_assert_true (until (drawn_since, GINT_TO_POINTER (drawn)));
    settle ();
    g_assert_cmpint (text_changes, ==, 2);
    g_assert_true (g_str_has_prefix (families (w.library), "VibeOS Roboto"));
    g_assert_true (g_str_has_prefix (families (w.app_text), "VibeOS Roboto"));
    g_assert_cmpstr (drawn_families, ==, "VibeOS Roboto");
  }
  gtk_window_destroy (GTK_WINDOW (window));
}

int
main (int argc, char **argv)
{
  if (!gtk_init_check ())
    {
      g_printerr ("test-live-theme: no display\n");
      return 77;
    }
  g_test_init (&argc, &argv, NULL);
#if !GTK_CHECK_VERSION (4, 20, 0)
  /* GTK before 4.20 has no @media rules: libvibeos's High contrast ones are a warning there (a build machine's GTK),
   * not the test's failure; criticals still are */
  g_log_set_always_fatal (G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
#endif
  g_test_add_func ("/theme/live", test_live);
  return g_test_run ();
}
