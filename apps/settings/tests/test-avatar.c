/* test-avatar: the user's picture (ns-avatar.c).
 *
 *   square     a picture cut to its centre square and made 512 px, landscape, portrait, large and small
 *   limit      a picture whose PNG would pass AccountsService's 1 MiB is put on white, and is under it
 *   not        a file that is not a picture is refused
 *   chosen     IconFile as a picture the user chose, or the default AccountsService gives without one
 *   shown      the file shown: IconFile, else ~/.face, else VibeOS's logo, else none
 *   accounts   with the stand-in AccountsService (avatar.sh: NS_TEST_STANDIN=1 and its bus as the system bus), the
 *              picture set and taken away through SetIconFile, and a picture over the limit refused; skipped without
 *              it, never on the system's own bus */
#include "../src/ns-avatar.h"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>

static char *dir;

static char *
path (const char *name)
{
  return g_build_filename (dir, name, NULL);
}

/* a picture of three bands across its longer side: red, green over the centre square, blue */
static GFile *
banded (const char *name, int w, int h, const char *type)
{
  g_autoptr (GdkPixbuf) p = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, w, h);
  int side = MIN (w, h), stride = gdk_pixbuf_get_rowstride (p);
  guchar *px = gdk_pixbuf_get_pixels (p);
  g_autofree char *file = path (name);

  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      int along = w > h ? x : y, before = (MAX (w, h) - side) / 2;
      guchar *c = px + y * stride + x * 3;
      c[0] = along < before ? 255 : 0;
      c[1] = along >= before && along < before + side ? 255 : 0;
      c[2] = along >= before + side ? 255 : 0;
    }
  g_assert_true (gdk_pixbuf_save (p, file, type, NULL, NULL));
  return g_file_new_for_path (file);
}

static GdkPixbuf *
made (const char *name, GFile *source)
{
  g_autofree char *dest = path (name);
  g_autoptr (GError) error = NULL;
  GStatBuf st;

  g_assert_true (ns_avatar_square_png (source, dest, NS_AVATAR_SIZE, &error));
  g_assert_no_error (error);
  g_assert_cmpint (g_stat (dest, &st), ==, 0);
  g_assert_cmpint (st.st_size, <=, NS_AVATAR_MAX_BYTES);
  GdkPixbuf *p = gdk_pixbuf_new_from_file (dest, &error);
  g_assert_no_error (error);
  g_assert_cmpint (gdk_pixbuf_get_width (p), ==, NS_AVATAR_SIZE);
  g_assert_cmpint (gdk_pixbuf_get_height (p), ==, NS_AVATAR_SIZE);
  return p;
}

/* the pixels near the edges (40 px in: a JPEG's 16 px blocks smear colour across the bands' edges) and in the
 * middle are green: nothing of the red and blue bands is left, which a picture squeezed into the square would have
 * there */
static void
all_green (GdkPixbuf *p)
{
  const int at[] = { 40, NS_AVATAR_SIZE / 2, NS_AVATAR_SIZE - 41 };
  int n = gdk_pixbuf_get_n_channels (p), stride = gdk_pixbuf_get_rowstride (p);
  const guchar *px = gdk_pixbuf_read_pixels (p);

  for (guint i = 0; i < G_N_ELEMENTS (at); i++)
    for (guint j = 0; j < G_N_ELEMENTS (at); j++) {
      const guchar *c = px + at[j] * stride + at[i] * n;
      if (c[0] > 48 || c[1] < 207 || c[2] > 48)
        g_error ("(%d, %d) is %d %d %d, not green", at[i], at[j], c[0], c[1], c[2]);
    }
}

static void
test_square (void)
{
  const struct { const char *name; int w, h; const char *type; } cases[] = {
    { "landscape.png", 300, 200, "png" },
    { "portrait.jpeg", 200, 400, "jpeg" },
    { "camera.jpeg", 4000, 3000, "jpeg" },     /* decoded at a size near the square's */
    { "small.png", 64, 48, "png" },            /* made larger */
  };

  for (guint i = 0; i < G_N_ELEMENTS (cases); i++) {
    g_autoptr (GFile) source = banded (cases[i].name, cases[i].w, cases[i].h, cases[i].type);
    g_autofree char *out = g_strconcat (cases[i].name, ".out.png", NULL);
    g_autoptr (GdkPixbuf) p = made (out, source);
    all_green (p);
  }
}

static void
test_limit (void)
{
  /* noise with transparency: as a PNG it is larger than 1 MiB */
  g_autoptr (GdkPixbuf) p = gdk_pixbuf_new (GDK_COLORSPACE_RGB, TRUE, 8, NS_AVATAR_SIZE, NS_AVATAR_SIZE);
  g_autoptr (GRand) r = g_rand_new_with_seed (5);
  guchar *px = gdk_pixbuf_get_pixels (p);
  gsize len = 0;
  g_autofree char *raw = path ("noise.png");
  g_autofree char *png = NULL;

  for (gsize i = 0; i < gdk_pixbuf_get_byte_length (p); i++)
    px[i] = g_rand_int_range (r, 0, 256);
  g_assert_true (gdk_pixbuf_save_to_buffer (p, &png, &len, "png", NULL, "compression", "9", NULL));
  g_assert_cmpuint (len, >, NS_AVATAR_MAX_BYTES);
  g_assert_true (g_file_set_contents (raw, png, len, NULL));
  g_autoptr (GFile) source = g_file_new_for_path (raw);
  g_autoptr (GdkPixbuf) out = made ("noise.out.png", source);
  g_assert_false (gdk_pixbuf_get_has_alpha (out));
}

static void
test_not (void)
{
  g_autofree char *text = path ("notes.txt");
  g_autofree char *dest = path ("notes.out.png");
  g_autoptr (GError) error = NULL;

  g_assert_true (g_file_set_contents (text, "not a picture\n", -1, NULL));
  g_autoptr (GFile) source = g_file_new_for_path (text);
  g_assert_false (ns_avatar_square_png (source, dest, NS_AVATAR_SIZE, &error));
  g_assert_nonnull (error);
  g_assert_false (g_file_test (dest, G_FILE_TEST_EXISTS));
}

static void
test_chosen (void)
{
  g_assert_false (ns_avatar_is_chosen (NULL, "/home/user"));
  g_assert_false (ns_avatar_is_chosen ("", "/home/user"));
  g_assert_false (ns_avatar_is_chosen ("/home/user/.face", "/home/user"));
  g_assert_true (ns_avatar_is_chosen ("/var/lib/AccountsService/icons/user", "/home/user"));
  g_assert_true (ns_avatar_is_chosen ("/usr/share/pixmaps/faces/sunflower.jpg", "/home/user"));
  g_assert_true (ns_avatar_is_chosen ("/home/other/.face", "/home/user"));
}

static void
test_shown (void)
{
  g_autofree char *home = path ("home");
  g_autofree char *face = g_build_filename (home, ".face", NULL);
  g_autofree char *logo = path ("vibeos.png");
  g_autofree char *icon = path ("icon");
  g_autofree char *gone = path ("gone");
  char *s;

  g_assert_cmpint (g_mkdir_with_parents (home, 0700), ==, 0);
  g_assert_true (g_file_set_contents (logo, "logo", -1, NULL));
  g_assert_true (g_file_set_contents (icon, "icon", -1, NULL));
  /* ~/.face as vibeos-default-face makes it: a link to the logo */
  g_assert_cmpint (symlink (logo, face), ==, 0);

  g_assert_cmpstr ((s = ns_avatar_shown_file (icon, home, logo)), ==, icon);
  g_free (s);
  g_assert_cmpstr ((s = ns_avatar_shown_file ("", home, logo)), ==, face);
  g_free (s);
  g_assert_cmpstr ((s = ns_avatar_shown_file (gone, home, logo)), ==, face);
  g_free (s);
  g_assert_cmpint (g_unlink (face), ==, 0);
  g_assert_cmpstr ((s = ns_avatar_shown_file (face, home, logo)), ==, logo);
  g_free (s);
  /* an empty file is no picture */
  g_assert_true (g_file_set_contents (icon, "", 0, NULL));
  g_assert_cmpstr ((s = ns_avatar_shown_file (icon, home, logo)), ==, logo);
  g_free (s);
  g_assert_cmpint (g_unlink (logo), ==, 0);
  g_assert_null (ns_avatar_shown_file (icon, home, logo));
}

/* ---- against the stand-in AccountsService ---- */

static GMainLoop *loop;

static void
set_done (GObject *src, GAsyncResult *res, gpointer error)
{
  ns_avatar_set_finish (G_DBUS_CONNECTION (src), res, error);
  g_main_loop_quit (loop);
}

static gboolean
set (GDBusConnection *bus, const char *user, const char *file, GError **error)
{
  ns_avatar_set (bus, user, file, NULL, set_done, error);
  g_main_loop_run (loop);
  return *error == NULL;
}

static char *
icon_file (GDBusConnection *bus, const char *user)
{
  g_autoptr (GVariant) v = g_dbus_connection_call_sync (bus, "org.freedesktop.Accounts", user,
                                                        "org.freedesktop.DBus.Properties", "Get",
                                                        g_variant_new ("(ss)", "org.freedesktop.Accounts.User",
                                                                       "IconFile"),
                                                        G_VARIANT_TYPE ("(v)"), G_DBUS_CALL_FLAGS_NONE, -1, NULL,
                                                        NULL);
  g_autoptr (GVariant) inner = NULL;

  g_assert_nonnull (v);
  g_variant_get (v, "(v)", &inner);
  return g_variant_dup_string (inner, NULL);
}

static void
test_accounts (void)
{
  if (g_strcmp0 (g_getenv ("NS_TEST_STANDIN"), "1")) {
    g_test_skip ("no stand-in AccountsService (avatar.sh starts one)");
    return;
  }
  g_autoptr (GError) error = NULL;
  g_autoptr (GDBusConnection) bus = g_bus_get_sync (G_BUS_TYPE_SYSTEM, NULL, &error);
  g_assert_no_error (error);
  g_autoptr (GVariant) found = g_dbus_connection_call_sync (bus, "org.freedesktop.Accounts",
                                                            "/org/freedesktop/Accounts", "org.freedesktop.Accounts",
                                                            "FindUserById", g_variant_new ("(x)", (gint64) getuid ()),
                                                            G_VARIANT_TYPE ("(o)"), G_DBUS_CALL_FLAGS_NONE, -1, NULL,
                                                            &error);
  g_assert_no_error (error);
  const char *user;
  g_variant_get (found, "(&o)", &user);
  const char *home = g_getenv ("NS_TEST_HOME"), *icons = g_getenv ("NS_TEST_ICONS");
  g_assert_nonnull (home);
  g_assert_nonnull (icons);
  loop = g_main_loop_new (NULL, FALSE);

  /* none chosen: ~/.face */
  g_autofree char *before = icon_file (bus, user);
  g_assert_false (ns_avatar_is_chosen (before, home));

  /* a picture made and set: AccountsService's copy is IconFile, the same bytes */
  g_autoptr (GFile) source = banded ("chosen.jpeg", 640, 480, "jpeg");
  g_autofree char *png = path ("chosen.png");
  g_assert_true (ns_avatar_square_png (source, png, NS_AVATAR_SIZE, &error));
  g_assert_true (set (bus, user, png, &error));
  g_assert_no_error (error);
  g_autofree char *after = icon_file (bus, user);
  g_autofree char *copy = g_build_filename (icons, "user", NULL);
  g_assert_cmpstr (after, ==, copy);
  g_assert_true (ns_avatar_is_chosen (after, home));
  g_autofree char *a = NULL, *b = NULL;
  gsize la, lb;
  g_assert_true (g_file_get_contents (png, &a, &la, NULL));
  g_assert_true (g_file_get_contents (copy, &b, &lb, NULL));
  g_assert_true (la == lb && memcmp (a, b, la) == 0);

  /* a file over the limit is refused, and the picture stays */
  g_autofree char *big = path ("big.png");
  g_autofree char *zeros = g_malloc0 (NS_AVATAR_MAX_BYTES + 1);
  g_assert_true (g_file_set_contents (big, zeros, NS_AVATAR_MAX_BYTES + 1, NULL));
  g_assert_false (set (bus, user, big, &error));
  g_assert_nonnull (error);
  g_clear_error (&error);
  g_autofree char *kept = icon_file (bus, user);
  g_assert_cmpstr (kept, ==, copy);

  /* taken away: no copy, not chosen, and the default shown again */
  g_assert_true (set (bus, user, "", &error));
  g_assert_no_error (error);
  g_autofree char *removed = icon_file (bus, user);
  g_assert_false (ns_avatar_is_chosen (removed, home));
  g_assert_false (g_file_test (copy, G_FILE_TEST_EXISTS));
  g_main_loop_unref (loop);
}

/* the test's own directory, made by g_dir_make_tmp, and what it made in it */
static void
rm_rf (const char *at)
{
  g_autoptr (GDir) d = g_dir_open (at, 0, NULL);

  for (const char *n; d && (n = g_dir_read_name (d));) {
    g_autofree char *p = g_build_filename (at, n, NULL);
    if (g_file_test (p, G_FILE_TEST_IS_DIR) && !g_file_test (p, G_FILE_TEST_IS_SYMLINK))
      rm_rf (p);
    else
      g_unlink (p);
  }
  g_rmdir (at);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  dir = g_dir_make_tmp ("test-avatar-XXXXXX", NULL);
  g_assert_nonnull (dir);
  g_test_add_func ("/avatar/square", test_square);
  g_test_add_func ("/avatar/limit", test_limit);
  g_test_add_func ("/avatar/not", test_not);
  g_test_add_func ("/avatar/chosen", test_chosen);
  g_test_add_func ("/avatar/shown", test_shown);
  g_test_add_func ("/avatar/accounts", test_accounts);
  int status = g_test_run ();
  rm_rf (dir);
  return status;
}
