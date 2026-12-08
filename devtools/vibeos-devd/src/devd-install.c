#include "devd-install.h"

#include <string.h>

#define INSTALLER_NAME  "vibeos.Installer"
#define INSTALLER_PATH  "/vibeos/Installer"
#define INSTALLER_IFACE "vibeos.Installer1"
#define CALL_TIMEOUT_MS 60000

struct _DevdInstall {
  gint                refs;      /* the caller's, the subscription's and the watch's */
  GDBusConnection    *bus;
  char               *owner;     /* App Installer's unique name: the signals that count come from it */
  guint               job;       /* its job */
  guint               subscription;
  guint               watch;
  gboolean            ended;
  DevdInstallProgress progress;
  DevdInstallDone     done;
  gpointer            data;
};

static DevdInstall *
install_ref (DevdInstall *self)
{
  g_atomic_int_inc (&self->refs);
  return self;
}

static void
install_unref (gpointer data)
{
  DevdInstall *self = data;

  if (!g_atomic_int_dec_and_test (&self->refs))
    return;
  g_clear_object (&self->bus);
  g_free (self->owner);
  g_free (self);
}

static void
end (DevdInstall *self, const char *result, const char *message)
{
  if (self->ended)
    return;
  self->ended = TRUE;
  if (self->done)
    self->done (result, message, self->data);
}

static void
on_signal (GDBusConnection *bus, const char *sender, const char *path, const char *iface, const char *signal,
           GVariant *params, gpointer data)
{
  DevdInstall *self = data;
  guint job;

  /* a unicast signal can come from anyone on the bus: only App Installer's own, for this job, count */
  if (self->ended || g_strcmp0 (sender, self->owner))
    return;
  if (!strcmp (signal, "Progress") && g_variant_is_of_type (params, G_VARIANT_TYPE ("(uis)"))) {
    const char *status;
    int percent;

    g_variant_get (params, "(ui&s)", &job, &percent, &status);
    if (job == self->job && self->progress)
      self->progress (status, percent, self->data);
  } else if (!strcmp (signal, "Finished") && g_variant_is_of_type (params, G_VARIANT_TYPE ("(uss)"))) {
    const char *result, *message;

    g_variant_get (params, "(u&s&s)", &job, &result, &message);
    if (job == self->job)
      end (self, result, message);
  }
}

static void
on_vanished (GDBusConnection *bus, const char *name, gpointer data)
{
  end (data, "failed", "App Installer stopped before it finished");
}

DevdInstall *
devd_install_start (const char *path, DevdInstallProgress progress, DevdInstallDone done, gpointer data,
                    GError **error)
{
  g_autoptr (GDBusConnection) bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, error);
  g_autoptr (GDBusMessage) call = NULL;
  g_autoptr (GDBusMessage) reply = NULL;
  GVariantBuilder options;
  DevdInstall *self;
  GVariant *body;

  if (!bus)
    return NULL;
  self = g_new0 (DevdInstall, 1);
  self->refs = 1;
  self->bus = g_object_ref (bus);
  self->progress = progress;
  self->done = done;
  self->data = data;
  /* subscribed before the call: what App Installer sends before its answer arrives waits in the main loop */
  self->subscription = g_dbus_connection_signal_subscribe (bus, NULL, INSTALLER_IFACE, NULL, INSTALLER_PATH, NULL,
                                                           G_DBUS_SIGNAL_FLAGS_NONE, on_signal, install_ref (self),
                                                           install_unref);

  g_variant_builder_init (&options, G_VARIANT_TYPE ("a{sv}"));
  call = g_dbus_message_new_method_call (INSTALLER_NAME, INSTALLER_PATH, INSTALLER_IFACE, "InstallFile");
  g_dbus_message_set_body (call, g_variant_new ("(sa{sv})", path, &options));
  reply = g_dbus_connection_send_message_with_reply_sync (bus, call, G_DBUS_SEND_MESSAGE_FLAGS_NONE, CALL_TIMEOUT_MS,
                                                         NULL, NULL, error);
  if (reply && g_dbus_message_to_gerror (reply, error))
    g_clear_object (&reply);
  body = reply ? g_dbus_message_get_body (reply) : NULL;
  if (!reply || !body || !g_variant_is_of_type (body, G_VARIANT_TYPE ("(u)")) || !g_dbus_message_get_sender (reply)) {
    if (error && *error)
      g_dbus_error_strip_remote_error (*error);
    else
      g_set_error_literal (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "App Installer gave no job");
    g_prefix_error (error, "App Installer cannot be asked: ");
    devd_install_free (self);
    return NULL;
  }
  g_variant_get (body, "(u)", &self->job);
  self->owner = g_strdup (g_dbus_message_get_sender (reply));
  self->watch = g_bus_watch_name_on_connection (bus, self->owner, G_BUS_NAME_WATCHER_FLAGS_NONE, NULL, on_vanished,
                                                install_ref (self), install_unref);
  return self;
}

void
devd_install_cancel (DevdInstall *self)
{
  if (!self || self->ended)
    return;
  g_dbus_connection_call (self->bus, self->owner, INSTALLER_PATH, INSTALLER_IFACE, "Cancel",
                          g_variant_new ("(u)", self->job), NULL, G_DBUS_CALL_FLAGS_NONE, CALL_TIMEOUT_MS, NULL, NULL,
                          NULL);
}

void
devd_install_free (DevdInstall *self)
{
  if (!self)
    return;
  /* no callback after this, even one the main loop has waiting */
  self->ended = TRUE;
  self->progress = NULL;
  self->done = NULL;
  if (self->subscription)
    g_dbus_connection_signal_unsubscribe (self->bus, self->subscription);
  if (self->watch)
    g_bus_unwatch_name (self->watch);
  self->subscription = self->watch = 0;
  install_unref (self);
}
