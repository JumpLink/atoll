/* The user's picture: see ns-avatar.h. */
#include "ns-avatar.h"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <unistd.h>

/* a camera's picture is decoded only as large as the square needs: its shorter side at `size` */
static void
size_prepared (GdkPixbufLoader *loader, int width, int height, gpointer size)
{
  int s = GPOINTER_TO_INT (size), shorter = MIN (width, height);

  if (shorter > s)
    gdk_pixbuf_loader_set_size (loader, MAX (1, (int) ((gint64) width * s / shorter)),
                                MAX (1, (int) ((gint64) height * s / shorter)));
}

static GdkPixbuf *
load (GFile *source, int size, GError **error)
{
  g_autoptr (GFileInputStream) in = g_file_read (source, NULL, error);
  g_autoptr (GdkPixbufLoader) loader = NULL;
  guchar buf[64 * 1024];
  gssize n;

  if (!in)
    return NULL;
  loader = gdk_pixbuf_loader_new ();
  g_signal_connect (loader, "size-prepared", G_CALLBACK (size_prepared), GINT_TO_POINTER (size));
  while ((n = g_input_stream_read (G_INPUT_STREAM (in), buf, sizeof buf, NULL, error)) > 0)
    if (!gdk_pixbuf_loader_write (loader, buf, n, error)) {
      gdk_pixbuf_loader_close (loader, NULL);
      return NULL;
    }
  if (n < 0) {
    gdk_pixbuf_loader_close (loader, NULL);
    return NULL;
  }
  if (!gdk_pixbuf_loader_close (loader, error))
    return NULL;
  GdkPixbuf *pixbuf = gdk_pixbuf_loader_get_pixbuf (loader);
  if (!pixbuf) {
    g_set_error_literal (error, GDK_PIXBUF_ERROR, GDK_PIXBUF_ERROR_UNKNOWN_TYPE, "not a picture");
    return NULL;
  }
  /* upright, as the camera's EXIF orientation says it was held */
  return gdk_pixbuf_apply_embedded_orientation (pixbuf);
}

gboolean
ns_avatar_square_png (GFile *source, const char *dest, int size, GError **error)
{
  g_autoptr (GdkPixbuf) picture = load (source, size, error);

  if (!picture)
    return FALSE;
  int w = gdk_pixbuf_get_width (picture), h = gdk_pixbuf_get_height (picture), side = MIN (w, h);
  g_autoptr (GdkPixbuf) centre = gdk_pixbuf_new_subpixbuf (picture, (w - side) / 2, (h - side) / 2, side, side);
  g_autoptr (GdkPixbuf) square = side == size ? g_object_ref (centre)
                                              : gdk_pixbuf_scale_simple (centre, size, size, GDK_INTERP_BILINEAR);
  g_autofree char *png = NULL;
  gsize len = 0;

  if (!square || !gdk_pixbuf_save_to_buffer (square, &png, &len, "png", error, "compression", "9", NULL))
    return FALSE;
  if (len > NS_AVATAR_MAX_BYTES && gdk_pixbuf_get_has_alpha (square)) {
    /* without its transparency, on white: 3 bytes a pixel at most, well under the limit */
    g_autoptr (GdkPixbuf) flat = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, size, size);
    gdk_pixbuf_fill (flat, 0xffffffff);
    gdk_pixbuf_composite (square, flat, 0, 0, size, size, 0, 0, 1, 1, GDK_INTERP_NEAREST, 255);
    g_clear_pointer (&png, g_free);
    if (!gdk_pixbuf_save_to_buffer (flat, &png, &len, "png", error, "compression", "9", NULL))
      return FALSE;
  }
  if (len > NS_AVATAR_MAX_BYTES) {
    g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "the picture takes %" G_GSIZE_FORMAT " bytes", len);
    return FALSE;
  }
  return g_file_set_contents (dest, png, len, error);
}

typedef struct {
  GFile *source;
  char  *dest;
  int    size;
} Job;

static void
job_free (Job *job)
{
  g_object_unref (job->source);
  g_free (job->dest);
  g_free (job);
}

static void
square_thread (GTask *task, gpointer object, gpointer data, GCancellable *cancellable)
{
  Job *job = data;
  GError *error = NULL;

  if (ns_avatar_square_png (job->source, job->dest, job->size, &error))
    g_task_return_boolean (task, TRUE);
  else
    g_task_return_error (task, error);
}

void
ns_avatar_square_png_async (GFile *source, const char *dest, int size, GCancellable *cancellable,
                            GAsyncReadyCallback callback, gpointer data)
{
  g_autoptr (GTask) task = g_task_new (NULL, cancellable, callback, data);
  Job *job = g_new0 (Job, 1);

  job->source = g_object_ref (source);
  job->dest = g_strdup (dest);
  job->size = size;
  g_task_set_task_data (task, job, (GDestroyNotify) job_free);
  g_task_run_in_thread (task, square_thread);
}

gboolean
ns_avatar_square_png_finish (GAsyncResult *result, GError **error)
{
  return g_task_propagate_boolean (G_TASK (result), error);
}

gboolean
ns_avatar_is_chosen (const char *icon_file, const char *home)
{
  g_autofree char *face = g_build_filename (home, ".face", NULL);

  return icon_file && *icon_file && g_strcmp0 (icon_file, face) != 0;
}

/* a picture file to show: there, a regular file (a link to one too), not empty and not huge */
static gboolean
showable (const char *path)
{
  GStatBuf st;

  return path && *path && g_stat (path, &st) == 0 && S_ISREG (st.st_mode) && st.st_size > 0 &&
         st.st_size <= 4 << 20 && g_access (path, R_OK) == 0;
}

char *
ns_avatar_shown_file (const char *icon_file, const char *home, const char *fallback)
{
  g_autofree char *face = g_build_filename (home, ".face", NULL);

  if (showable (icon_file))
    return g_strdup (icon_file);
  if (showable (face))
    return g_steal_pointer (&face);
  if (showable (fallback))
    return g_strdup (fallback);
  return NULL;
}

void
ns_avatar_set (GDBusConnection *system, const char *user_path, const char *file, GCancellable *cancellable,
               GAsyncReadyCallback callback, gpointer data)
{
  g_dbus_connection_call (system, "org.freedesktop.Accounts", user_path, "org.freedesktop.Accounts.User",
                          "SetIconFile", g_variant_new ("(s)", file), G_VARIANT_TYPE ("()"),
                          G_DBUS_CALL_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION, -1, cancellable, callback, data);
}

gboolean
ns_avatar_set_finish (GDBusConnection *system, GAsyncResult *result, GError **error)
{
  g_autoptr (GVariant) v = g_dbus_connection_call_finish (system, result, error);

  return v != NULL;
}
