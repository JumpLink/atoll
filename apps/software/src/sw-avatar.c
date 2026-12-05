/* The user's picture on the store: see sw-avatar.h. */
#include "sw-avatar.h"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib/gstdio.h>
#include <unistd.h>

#define ACCOUNTS "org.freedesktop.Accounts"

gboolean
sw_avatar_is_chosen (const char *icon_file, const char *home)
{
  g_autofree char *face = home ? g_build_filename (home, ".face", NULL) : NULL;

  return icon_file && *icon_file && g_strcmp0 (icon_file, face) != 0;
}

/* ---- the picture, from AccountsService ---- */

static void
on_props (GObject *src, GAsyncResult *res, gpointer data)
{
  g_autoptr (GTask) task = data;
  g_autoptr (GError) error = NULL;
  g_autoptr (GVariant) v = g_dbus_connection_call_finish (G_DBUS_CONNECTION (src), res, &error);
  g_autoptr (GVariant) props = NULL;
  const char *icon = NULL, *home = NULL;

  if (!v) {
    g_task_return_error (task, g_steal_pointer (&error));
    return;
  }
  g_variant_get (v, "(@a{sv})", &props);
  g_variant_lookup (props, "IconFile", "&s", &icon);
  g_variant_lookup (props, "HomeDirectory", "&s", &home);
  g_task_return_pointer (task, sw_avatar_is_chosen (icon, home && *home ? home : g_get_home_dir ())
                                 && g_access (icon, R_OK) == 0 ? g_strdup (icon) : NULL, g_free);
}

static void
on_user (GObject *src, GAsyncResult *res, gpointer data)
{
  g_autoptr (GTask) task = data;
  g_autoptr (GError) error = NULL;
  g_autoptr (GVariant) v = g_dbus_connection_call_finish (G_DBUS_CONNECTION (src), res, &error);
  const char *path;

  if (!v) {
    g_task_return_error (task, g_steal_pointer (&error));
    return;
  }
  g_variant_get (v, "(&o)", &path);
  g_dbus_connection_call (G_DBUS_CONNECTION (src), ACCOUNTS, path, "org.freedesktop.DBus.Properties", "GetAll",
                          g_variant_new ("(s)", ACCOUNTS ".User"), G_VARIANT_TYPE ("(a{sv})"), G_DBUS_CALL_FLAGS_NONE,
                          5000, g_task_get_cancellable (task), on_props, g_object_ref (task));
}

static void
on_bus (GObject *src, GAsyncResult *res, gpointer data)
{
  g_autoptr (GTask) task = data;
  g_autoptr (GError) error = NULL;
  g_autoptr (GDBusConnection) bus = g_bus_get_finish (res, &error);

  if (!bus) {
    g_task_return_error (task, g_steal_pointer (&error));
    return;
  }
  g_dbus_connection_call (bus, ACCOUNTS, "/org/freedesktop/Accounts", ACCOUNTS, "FindUserById",
                          g_variant_new ("(x)", (gint64) getuid ()), G_VARIANT_TYPE ("(o)"), G_DBUS_CALL_FLAGS_NONE,
                          5000, g_task_get_cancellable (task), on_user, g_object_ref (task));
}

void
sw_avatar_lookup (GCancellable *cancellable, GAsyncReadyCallback callback, gpointer data)
{
  GTask *task = g_task_new (NULL, cancellable, callback, data);

  g_bus_get (G_BUS_TYPE_SYSTEM, cancellable, on_bus, task);
}

char *
sw_avatar_lookup_finish (GAsyncResult *result, GError **error)
{
  return g_task_propagate_pointer (G_TASK (result), error);
}

/* ---- the picture as sent ---- */

static void
size_prepared (GdkPixbufLoader *loader, int width, int height, gpointer size)
{
  int s = GPOINTER_TO_INT (size), shorter = MIN (width, height);

  /* decoded only as large as the square needs */
  if (shorter > s)
    gdk_pixbuf_loader_set_size (loader, MAX (1, (int) ((gint64) width * s / shorter)),
                                MAX (1, (int) ((gint64) height * s / shorter)));
}

GBytes *
sw_avatar_prepare (const char *path, int size, GError **error)
{
  g_autofree char *contents = NULL;
  gsize length = 0;
  g_autoptr (GdkPixbufLoader) loader = NULL;
  g_autoptr (GdkPixbuf) upright = NULL, square = NULL;
  char *png = NULL;
  gsize png_length = 0;

  /* a picture AccountsService keeps is 1 MB at most; anything much larger is not one to send */
  if (!g_file_get_contents (path, &contents, &length, error))
    return NULL;
  if (length > 16 << 20) {
    g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, "the picture is too large");
    return NULL;
  }
  loader = gdk_pixbuf_loader_new ();
  g_signal_connect (loader, "size-prepared", G_CALLBACK (size_prepared), GINT_TO_POINTER (size));
  if (!gdk_pixbuf_loader_write (loader, (const guchar *) contents, length, error)) {
    gdk_pixbuf_loader_close (loader, NULL);
    return NULL;
  }
  if (!gdk_pixbuf_loader_close (loader, error))
    return NULL;
  if (!gdk_pixbuf_loader_get_pixbuf (loader)) {
    g_set_error_literal (error, GDK_PIXBUF_ERROR, GDK_PIXBUF_ERROR_UNKNOWN_TYPE, "not a picture");
    return NULL;
  }
  upright = gdk_pixbuf_apply_embedded_orientation (gdk_pixbuf_loader_get_pixbuf (loader));
  int w = gdk_pixbuf_get_width (upright), h = gdk_pixbuf_get_height (upright), side = MIN (w, h);
  g_autoptr (GdkPixbuf) centre = gdk_pixbuf_new_subpixbuf (upright, (w - side) / 2, (h - side) / 2, side, side);
  /* a copy of the pixels alone: gdk-pixbuf keeps a decoded picture's options (its EXIF orientation, an ICC
   * profile) on the pixbuf, and a copy made by scaling has none of them */
  square = gdk_pixbuf_scale_simple (centre, size, size, GDK_INTERP_BILINEAR);
  if (!square || !gdk_pixbuf_save_to_buffer (square, &png, &png_length, "png", error, "compression", "9", NULL))
    return NULL;
  return g_bytes_new_take (png, png_length);
}

char *
sw_avatar_hash (GBytes *png)
{
  return g_compute_checksum_for_bytes (G_CHECKSUM_SHA256, png);
}

SwAvatarStep
sw_avatar_step (const char *sent, const char *now)
{
  if (now)
    return g_strcmp0 (sent, now) ? SW_AVATAR_UPLOAD : SW_AVATAR_KEEP;
  return sent ? SW_AVATAR_DELETE : SW_AVATAR_KEEP;
}

/* ---- what was sent ---- */

static char *
state_file (void)
{
  return g_build_filename (g_get_user_state_dir (), "vibeos-software", "avatar.ini", NULL);
}

char *
sw_avatar_sent_get (const char *store, const char *account)
{
  g_autofree char *file = state_file ();
  g_autoptr (GKeyFile) kf = g_key_file_new ();

  if (!store || !account || !g_key_file_load_from_file (kf, file, G_KEY_FILE_NONE, NULL))
    return NULL;
  return g_key_file_get_string (kf, store, account, NULL);
}

void
sw_avatar_sent_set (const char *store, const char *account, const char *hash)
{
  g_autofree char *file = state_file ();
  g_autofree char *dir = g_path_get_dirname (file);
  g_autoptr (GKeyFile) kf = g_key_file_new ();
  g_autoptr (GError) error = NULL;

  if (!store || !account)
    return;
  g_key_file_load_from_file (kf, file, G_KEY_FILE_KEEP_COMMENTS, NULL);
  if (hash)
    g_key_file_set_string (kf, store, account, hash);
  else
    g_key_file_remove_key (kf, store, account, NULL);
  g_mkdir_with_parents (dir, 0700);
  if (!g_key_file_save_to_file (kf, file, &error))
    g_message ("avatar: %s", error->message);
}

/* ---- bringing the store's copy up to date ---- */

/* one bringing up to date; it goes with its end (sync_done). A request cancelled on the way never answers
 * (sw_api_send), and then the few bytes here stay. */
typedef struct {
  SwApi        *api;
  char         *store, *account, *hash;
  GCancellable *cancellable;
  SwApiCallback callback;
  gpointer      data;
} Sync;

static void
sync_free (Sync *s)
{
  g_object_unref (s->api);
  g_free (s->store);
  g_free (s->account);
  g_free (s->hash);
  g_clear_object (&s->cancellable);
  g_free (s);
}

/* the end: `callback` with `result` (NULL: nothing was sent) or `error`; none when it was cancelled, as for the
 * store's requests (sw_api_send) */
static void
sync_done (Sync *s, SwApiResult *result, const SwApiError *error)
{
  SwApiResult none = { 0 };

  if (!g_cancellable_is_cancelled (s->cancellable))
    s->callback (error ? NULL : result ? result : &none, error, s->data);
  sync_free (s);
}

static void
on_sent (SwApiResult *result, const SwApiError *error, gpointer data)
{
  Sync *s = data;

  /* the store took it (or had nothing to delete): the hash is what it has now */
  if (!error || (!s->hash && error->status == 404))
    sw_avatar_sent_set (s->store, s->account, s->hash);
  else
    g_message ("avatar: the store answered %u %s", error->status, error->code ? error->code : "");
  sync_done (s, error ? NULL : result, error && !(!s->hash && error->status == 404) ? error : NULL);
}

static void
prepare_thread (GTask *task, gpointer object, gpointer path, GCancellable *cancellable)
{
  GError *error = NULL;
  GBytes *png = sw_avatar_prepare (path, SW_AVATAR_SIZE, &error);

  if (png)
    g_task_return_pointer (task, png, (GDestroyNotify) g_bytes_unref);
  else
    g_task_return_error (task, error);
}

static void
on_prepared (GObject *src, GAsyncResult *res, gpointer data)
{
  Sync *s = data;
  g_autoptr (GError) error = NULL;
  g_autoptr (GBytes) png = g_task_propagate_pointer (G_TASK (res), &error);

  if (!png) {
    /* not a picture after all: as if there were none, but the store's copy is left as it is */
    g_message ("avatar: %s", error->message);
    sync_done (s, NULL, NULL);
    return;
  }
  s->hash = sw_avatar_hash (png);
  g_autofree char *sent = sw_avatar_sent_get (s->store, s->account);
  if (sw_avatar_step (sent, s->hash) == SW_AVATAR_KEEP) {
    sync_done (s, NULL, NULL);
    return;
  }
  sw_api_upload (s->api, "/me/avatar", "avatar", "avatar.png", "image/png", png, s->cancellable, on_sent, s);
}

/* the picture now is `path` (NULL: none) */
static void
sync_with (Sync *s, const char *path)
{
  if (!path) {
    g_autofree char *sent = sw_avatar_sent_get (s->store, s->account);
    if (sw_avatar_step (sent, NULL) == SW_AVATAR_DELETE)
      sw_api_send (s->api, "DELETE", "/me/avatar", NULL, SW_API_NONE, s->cancellable, on_sent, s);
    else
      sync_done (s, NULL, NULL);
    return;
  }
  GTask *task = g_task_new (NULL, s->cancellable, on_prepared, s);
  g_task_set_task_data (task, g_strdup (path), g_free);
  g_task_run_in_thread (task, prepare_thread);
  g_object_unref (task);
}

static void
on_looked_up (GObject *src, GAsyncResult *res, gpointer data)
{
  Sync *s = data;
  g_autoptr (GError) error = NULL;
  g_autofree char *path = sw_avatar_lookup_finish (res, &error);

  if (error) {
    /* no AccountsService: nothing known, nothing changed */
    g_message ("avatar: %s", error->message);
    sync_done (s, NULL, NULL);
    return;
  }
  sync_with (s, path);
}

static Sync *
sync_new (SwApi *api, const char *account, GCancellable *cancellable, SwApiCallback callback, gpointer data)
{
  Sync *s = g_new0 (Sync, 1);

  s->api = g_object_ref (api);
  s->store = g_strdup (sw_api_get_base_url (api));
  s->account = g_strdup (account);
  s->cancellable = cancellable ? g_object_ref (cancellable) : NULL;
  s->callback = callback;
  s->data = data;
  return s;
}

void
sw_avatar_sync (SwApi *api, const char *account, GCancellable *cancellable, SwApiCallback callback, gpointer data)
{
  sw_avatar_lookup (cancellable, on_looked_up, sync_new (api, account, cancellable, callback, data));
}

void
sw_avatar_sync_file (SwApi *api, const char *account, const char *path, GCancellable *cancellable,
                     SwApiCallback callback, gpointer data)
{
  sync_with (sync_new (api, account, cancellable, callback, data), path);
}
