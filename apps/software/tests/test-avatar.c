/* The user's picture on the store (sw-avatar.c): which picture counts as the user's own, what is sent (the centre
 * square from the pixels, no metadata: a camera's GPS position never leaves the phone), when it is sent, and the
 * upload and the delete against a local SoupServer that answers as the store's /me/avatar does. The test's own
 * directories (G_TEST_OPTION_ISOLATE_DIRS) keep what was sent. gdk-pixbuf reads and writes pictures with glycin
 * (Debian's since 2.44), which finds its loaders in the system data directories: each test's own get a link to the
 * system's (picture_loaders). It tells a picture's type by GIO's MIME database, which stays the system's
 * (g_content_type_set_mime_dirs before g_test_init). */
#include "sw-avatar.h"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <libsoup/soup.h>
#include <string.h>
#include <unistd.h>

/* in the JPEG's EXIF, where a camera puts the place a photo was taken */
#define SECRET "GPSLatitude-48.8584-secret"

static SoupServer *server;
static char **system_data;   /* the system data directories, before the tests got their own */
static char *base_url;
static int uploads, deletes;
static GBytes *last_upload;

static void
handler (SoupServer *srv, SoupServerMessage *msg, const char *path, GHashTable *query, gpointer data)
{
  const char *method = soup_server_message_get_method (msg);
  const char *body = "{\"data\":{\"name\":\"Alex\",\"avatar_url\":null}}";

  if (strcmp (path, "/api/v1/me/avatar")) {
    soup_server_message_set_status (msg, 404, NULL);
    return;
  }
  if (!strcmp (method, "POST")) {
    SoupMessageHeaders *headers = soup_server_message_get_request_headers (msg);
    SoupMessageBody *in = soup_server_message_get_request_body (msg);
    g_autoptr (GBytes) bytes = soup_message_body_flatten (in);
    g_autoptr (SoupMultipart) form = soup_multipart_new_from_message (headers, bytes);
    SoupMessageHeaders *part_headers = NULL;
    GBytes *part = NULL;
    GHashTable *params = NULL;
    char *disposition = NULL;

    g_assert_nonnull (form);
    g_assert_cmpint (soup_multipart_get_length (form), ==, 1);
    g_assert_true (soup_multipart_get_part (form, 0, &part_headers, &part));
    g_assert_true (soup_message_headers_get_content_disposition (part_headers, &disposition, &params));
    g_assert_cmpstr (g_hash_table_lookup (params, "name"), ==, "avatar");
    g_assert_cmpstr (soup_message_headers_get_content_type (part_headers, NULL), ==, "image/png");
    g_free (disposition);
    g_hash_table_destroy (params);
    g_clear_pointer (&last_upload, g_bytes_unref);
    last_upload = g_bytes_ref (part);
    uploads++;
    body = "{\"data\":{\"name\":\"Alex\",\"avatar_url\":\"http://127.0.0.1/storage/avatars/a.png?v=1\"}}";
  } else if (!strcmp (method, "DELETE")) {
    deletes++;
  } else {
    soup_server_message_set_status (msg, 405, NULL);
    return;
  }
  soup_server_message_set_status (msg, 200, NULL);
  soup_server_message_set_response (msg, "application/json", SOUP_MEMORY_STATIC, body, strlen (body));
}

/* `name` of the system data directories in this test's own (its first system data directory), as a link */
static void
link_system_data (const char *name)
{
  const char *own = g_get_system_data_dirs ()[0];
  g_autofree char *link = g_build_filename (own, name, NULL);

  if (g_file_test (link, G_FILE_TEST_EXISTS))
    return;
  for (guint i = 0; system_data[i]; i++) {
    g_autofree char *there = g_build_filename (system_data[i], name, NULL);

    if (g_file_test (there, G_FILE_TEST_IS_DIR)) {
      g_assert_cmpint (g_mkdir_with_parents (own, 0700), ==, 0);
      g_assert_cmpint (symlink (there, link), ==, 0);
      return;
    }
  }
}

/* what gdk-pixbuf needs to read and write pictures, in this test's own data directories: glycin's loaders */
static void
picture_loaders (void)
{
  link_system_data ("glycin-loaders");
}

/* a JPEG photo taken with the phone on its side: 600 x 400, red above green, and an EXIF block that says it is to be
 * turned a quarter clockwise (orientation 6), and where it was taken (SECRET). Upright it is 400 x 600, green on the
 * left and red on the right. */
static char *
make_photo (void)
{
  g_autoptr (GdkPixbuf) p = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, 600, 400);
  guchar *px = gdk_pixbuf_get_pixels (p);
  int rs = gdk_pixbuf_get_rowstride (p);
  g_autoptr (GError) error = NULL;

  picture_loaders ();
  for (int y = 0; y < 400; y++)
    for (int x = 0; x < 600; x++) {
      guchar *o = px + y * rs + x * 3;
      o[0] = y < 200 ? 255 : 0;
      o[1] = y >= 200 ? 255 : 0;
      o[2] = 0;
    }
  g_autofree char *jpeg = NULL;
  gsize len = 0;
  gdk_pixbuf_save_to_buffer (p, &jpeg, &len, "jpeg", &error, "quality", "95", NULL);
  g_assert_no_error (error);
  /* APP1 "Exif": a little-endian TIFF header, its first IFD with one entry (0x0112 Orientation, a SHORT: 6) and no
   * next IFD, then the secret */
  static const guchar tiff[] = { 'I', 'I', 42, 0, 8, 0, 0, 0,
                                 1, 0, 0x12, 0x01, 3, 0, 1, 0, 0, 0, 6, 0, 0, 0,
                                 0, 0, 0, 0 };
  g_autoptr (GByteArray) out = g_byte_array_new ();
  gsize app1 = 2 + 6 + sizeof tiff + strlen (SECRET);
  const guchar head[] = { 0xff, 0xe1, (app1 >> 8) & 0xff, app1 & 0xff, 'E', 'x', 'i', 'f', 0, 0 };
  g_byte_array_append (out, (const guchar *) jpeg, 2);   /* SOI */
  g_byte_array_append (out, head, sizeof head);
  g_byte_array_append (out, tiff, sizeof tiff);
  g_byte_array_append (out, (const guchar *) SECRET, strlen (SECRET));
  g_byte_array_append (out, (const guchar *) jpeg + 2, len - 2);
  char *path = g_build_filename (g_get_user_cache_dir (), "photo.jpeg", NULL);
  g_mkdir_with_parents (g_get_user_cache_dir (), 0700);
  g_assert_true (g_file_set_contents (path, (const char *) out->data, out->len, NULL));
  return path;
}

static gboolean
contains (GBytes *bytes, const char *needle)
{
  gsize len;
  const char *data = g_bytes_get_data (bytes, &len);
  return memmem (data, len, needle, strlen (needle)) != NULL;
}

static void
test_chosen (void)
{
  g_assert_false (sw_avatar_is_chosen (NULL, "/home/user"));
  g_assert_false (sw_avatar_is_chosen ("", "/home/user"));
  g_assert_false (sw_avatar_is_chosen ("/home/user/.face", "/home/user"));
  g_assert_true (sw_avatar_is_chosen ("/var/lib/AccountsService/icons/user", "/home/user"));
}

static void
test_step (void)
{
  g_assert_cmpint (sw_avatar_step (NULL, NULL), ==, SW_AVATAR_KEEP);
  g_assert_cmpint (sw_avatar_step (NULL, "aa"), ==, SW_AVATAR_UPLOAD);
  g_assert_cmpint (sw_avatar_step ("aa", "aa"), ==, SW_AVATAR_KEEP);
  g_assert_cmpint (sw_avatar_step ("aa", "bb"), ==, SW_AVATAR_UPLOAD);
  g_assert_cmpint (sw_avatar_step ("aa", NULL), ==, SW_AVATAR_DELETE);
}

static void
test_prepare (void)
{
  g_autofree char *photo = make_photo ();
  g_autofree char *raw = NULL;
  gsize raw_len;
  g_assert_true (g_file_get_contents (photo, &raw, &raw_len, NULL));
  g_autoptr (GBytes) original = g_bytes_new (raw, raw_len);
  /* the photo has it, and still reads as a photo */
  g_assert_true (contains (original, SECRET));
  g_autoptr (GError) error = NULL;
  g_autoptr (GBytes) png = sw_avatar_prepare (photo, SW_AVATAR_SIZE, &error);
  g_assert_no_error (error);
  g_assert_false (contains (png, SECRET));
  g_assert_false (contains (png, "Exif"));
  g_assert_false (contains (png, "eXIf"));
  g_autoptr (GdkPixbufLoader) loader = gdk_pixbuf_loader_new_with_type ("png", &error);
  g_assert_no_error (error);
  g_assert_true (gdk_pixbuf_loader_write_bytes (loader, png, NULL));
  g_assert_true (gdk_pixbuf_loader_close (loader, NULL));
  GdkPixbuf *p = gdk_pixbuf_loader_get_pixbuf (loader);
  g_assert_cmpint (gdk_pixbuf_get_width (p), ==, SW_AVATAR_SIZE);
  g_assert_cmpint (gdk_pixbuf_get_height (p), ==, SW_AVATAR_SIZE);
  /* upright, turned once: green on the left, red on the right, top to bottom (not turned, it would be red above
   * green; turned twice, green above red) */
  guchar *px = gdk_pixbuf_get_pixels (p);
  int rs = gdk_pixbuf_get_rowstride (p), n = gdk_pixbuf_get_n_channels (p);
  for (int y = 8; y < SW_AVATAR_SIZE; y += 60) {
    guchar *left = px + y * rs + (SW_AVATAR_SIZE / 4) * n, *right = px + y * rs + (SW_AVATAR_SIZE * 3 / 4) * n;
    g_assert_cmpint (left[1], >, 200);
    g_assert_cmpint (left[0], <, 60);
    g_assert_cmpint (right[0], >, 200);
    g_assert_cmpint (right[1], <, 60);
  }
  /* the same picture makes the same bytes, so the same hash */
  g_autoptr (GBytes) again = sw_avatar_prepare (photo, SW_AVATAR_SIZE, NULL);
  g_autofree char *h1 = sw_avatar_hash (png), *h2 = sw_avatar_hash (again);
  g_assert_cmpstr (h1, ==, h2);
  /* not a picture */
  g_autofree char *text = g_build_filename (g_get_user_cache_dir (), "notes.png", NULL);
  g_assert_true (g_file_set_contents (text, "not a picture", -1, NULL));
  g_autoptr (GBytes) none = sw_avatar_prepare (text, SW_AVATAR_SIZE, &error);
  g_assert_null (none);
  g_assert_nonnull (error);
}

static void
test_sent (void)
{
  g_assert_null (sw_avatar_sent_get ("https://store.example", "7"));
  sw_avatar_sent_set ("https://store.example", "7", "abc");
  g_autofree char *a = sw_avatar_sent_get ("https://store.example", "7");
  g_assert_cmpstr (a, ==, "abc");
  /* another account, another store: their own */
  g_assert_null (sw_avatar_sent_get ("https://store.example", "8"));
  g_assert_null (sw_avatar_sent_get ("https://other.example", "7"));
  sw_avatar_sent_set ("https://store.example", "7", NULL);
  g_assert_null (sw_avatar_sent_get ("https://store.example", "7"));
}

typedef struct {
  gboolean done, sent, failed;
} Wait;

static void
on_synced (SwApiResult *result, const SwApiError *error, gpointer data)
{
  Wait *w = data;
  w->done = TRUE;
  w->failed = error != NULL;
  w->sent = result && result->data;
}

static Wait
sync_and_wait (SwApi *api, const char *path)
{
  Wait w = { 0 };
  sw_avatar_sync_file (api, "7", path, NULL, on_synced, &w);
  while (!w.done)
    g_main_context_iteration (NULL, TRUE);
  return w;
}

static void
test_sync (void)
{
  g_autofree char *cache = g_build_filename (g_get_user_cache_dir (), "api", NULL);
  g_autoptr (SwApi) api = sw_api_new (base_url, cache);
  g_autofree char *photo = make_photo ();
  Wait w;

  sw_api_set_token (api, "token");
  uploads = deletes = 0;
  /* nothing yet, no picture: nothing to do */
  w = sync_and_wait (api, NULL);
  g_assert_false (w.sent);
  g_assert_cmpint (uploads + deletes, ==, 0);
  /* a picture: sent, as a PNG without the photo's EXIF */
  w = sync_and_wait (api, photo);
  g_assert_true (w.sent);
  g_assert_false (w.failed);
  g_assert_cmpint (uploads, ==, 1);
  g_assert_true (contains (last_upload, "\x89PNG"));
  g_assert_false (contains (last_upload, SECRET));
  /* the same picture again: not sent again */
  w = sync_and_wait (api, photo);
  g_assert_false (w.sent);
  g_assert_cmpint (uploads, ==, 1);
  /* the picture removed on the phone: the store's copy is deleted, once */
  w = sync_and_wait (api, NULL);
  g_assert_true (w.sent);
  g_assert_cmpint (deletes, ==, 1);
  w = sync_and_wait (api, NULL);
  g_assert_cmpint (deletes, ==, 1);
  /* a picture again: sent again */
  w = sync_and_wait (api, photo);
  g_assert_cmpint (uploads, ==, 2);
}

int
main (int argc, char **argv)
{
  g_autoptr (GError) error = NULL;
  GSList *uris;

  system_data = g_strdupv ((char **) g_get_system_data_dirs ());
  /* a picture's type from the system's MIME database, not the test's own (empty) data directories */
  g_content_type_set_mime_dirs (NULL);
  g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
  server = soup_server_new (NULL, NULL);
  soup_server_add_handler (server, NULL, handler, NULL, NULL);
  if (!soup_server_listen_local (server, 0, SOUP_SERVER_LISTEN_IPV4_ONLY, &error))
    g_error ("listen: %s", error->message);
  uris = soup_server_get_uris (server);
  /* the server's root: the client adds the API's own path (/api/v1) */
  base_url = g_uri_to_string (uris->data);
  g_slist_free_full (uris, (GDestroyNotify) g_uri_unref);
  g_test_add_func ("/avatar/chosen", test_chosen);
  g_test_add_func ("/avatar/step", test_step);
  g_test_add_func ("/avatar/prepare", test_prepare);
  g_test_add_func ("/avatar/sent", test_sent);
  g_test_add_func ("/avatar/sync", test_sync);
  return g_test_run ();
}
