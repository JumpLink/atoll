/* SwUpdates: see sw-updates.h */
#include "sw-updates.h"
#include "sw-check.h"
#include "sw-device.h"
#include "sw-installer.h"
#include "sw-json.h"

#include <glib/gstdio.h>

#define RECHECK_MS 2000
/* while Software runs: how often it looks whether the last check is old, and how old is old. The wall clock, not the
 * monotonic one: a phone asleep for a night with Software open checks when it wakes. */
#define TICK_S     600
#define STALE_US   ((gint64) G_USEC_PER_SEC * 60 * 60)

struct _SwUpdates {
  GObject       parent_instance;
  GHashTable   *entries;      /* package -> JsonObject: the apps */
  JsonObject   *system;       /* the System update, or NULL */
  gboolean      checking, again, checked;
  SwApiError    error;
  gboolean      has_error;
  GCancellable *cancellable;
  GSettings    *settings;
  guint         recheck;
  guint         tick;
  gint64        asked_at;     /* the wall clock when the last check went out, 0 before the first */
  gint64        answered_at;  /* and when the last check answered */
  gint64        saved_at;     /* the suggested-updates file's change time when Software last wrote it */
  gint64        refreshed_for; /* that file's change time Software last checked again for (sw_updates_mark_seen) */
  GNetworkMonitor *monitor;   /* GLib's, for a metered network: NULL until it is made (sw_api_when_network_known) */
  gboolean      waiting;      /* a check nobody asked for came before it, and is made when it is */
  gboolean      system_ended; /* the System update's end was answered with a check */
};

G_DEFINE_FINAL_TYPE (SwUpdates, sw_updates, G_TYPE_OBJECT)

static guint changed_signal;

static void check_now (SwUpdates *self);

/* the setting allows a check nobody asked for; not known before the network monitor is made, and made then */
static gboolean
may_check (SwUpdates *self)
{
  g_autofree char *mode = self->settings ? g_settings_get_string (self->settings, "update-mode") : g_strdup ("wifi");

  if (!self->monitor)
    {
      self->waiting = TRUE;
      return FALSE;
    }
  return sw_check_allowed (mode, g_network_monitor_get_network_metered (self->monitor));
}

/* GLib's network monitor is made on a worker (sw_api_when_network_known): the NetworkManager one reads NetworkManager's
 * properties synchronously, which takes 25 s when NetworkManager owns its name and does not answer, and the window
 * would show nothing so long */
static void
on_network_known (gpointer data)
{
  SwUpdates *self = data;

  self->monitor = g_object_ref (g_network_monitor_get_default ());
  if (self->waiting)
    {
      self->waiting = FALSE;
      sw_updates_check (self, FALSE);
    }
}

static void
on_sources (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (GError) error = NULL;
  g_autoptr (GVariant) reply = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source), result, &error);

  if (!reply && !g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    g_debug ("RefreshSources: %s", error->message);
}

/* the package lists catch up with the store's updates (sw-check.h): an Update tapped later then finds them */
static void
refresh_sources (SwUpdates *self)
{
  g_autoptr (GDBusConnection) bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, NULL);
  g_autoptr (GPtrArray) entries = g_hash_table_get_values_as_ptr_array (self->entries);

  sw_check_refresh_sources (bus, entries, self->cancellable, on_sources, NULL);
}

static void
on_checked (SwApiResult *result, const SwApiError *error, gpointer data)
{
  SwUpdates *self = data;
  JsonArray *list = result ? sw_json_node_array (result->data) : NULL;

  self->checking = FALSE;
  if (self->has_error)
    sw_api_error_clear (&self->error);
  self->has_error = FALSE;
  if (error)
    {
      self->error = *error;
      self->error.code = g_strdup (error->code);
      self->error.message = g_strdup (error->message);
      self->error.reason = g_strdup (error->reason);
      self->error.fields = error->fields ? json_object_ref (error->fields) : NULL;
      self->has_error = TRUE;
    }
  else
    {
      g_hash_table_remove_all (self->entries);
      g_clear_pointer (&self->system, json_object_unref);
      for (guint i = 0; list && i < json_array_get_length (list); i++)
        {
          JsonObject *entry = sw_json_array_object (list, i);
          const char *package = sw_json_string (sw_json_object (entry, "app"), "package");

          if (sw_check_is_system (entry))
            {
              if (!self->system)
                self->system = json_object_ref (entry);
            }
          else if (package)
            g_hash_table_replace (self->entries, g_strdup (package), json_object_ref (entry));
        }
      self->checked = TRUE;
      self->answered_at = g_get_real_time ();
      refresh_sources (self);
    }
  g_signal_emit (self, changed_signal, 0);
  if (self->again)
    {
      self->again = FALSE;
      check_now (self);
    }
}

static void
check_now (SwUpdates *self)
{
  SwInstaller *installer = sw_installer_get_default ();
  GHashTable *installed = sw_installer_get_installed_all (installer);
  g_autoptr (JsonNode) body = NULL;

  if (self->checking)
    {
      self->again = TRUE;
      return;
    }
  if (!sw_installer_is_loaded (installer) || !g_hash_table_size (installed))
    return;
  body = sw_check_request (installed, sw_device_arch ());
  self->checking = TRUE;
  self->asked_at = g_get_real_time ();
  g_signal_emit (self, changed_signal, 0);
  sw_api_send (sw_api_get_default (), "POST", "/updates/check", body, SW_API_NO_TOKEN, self->cancellable,
               on_checked, self);
}

void
sw_updates_check (SwUpdates *self, gboolean asked)
{
  if (asked || may_check (self))
    check_now (self);
}

void
sw_updates_check_if_stale (SwUpdates *self)
{
  if (self->checking || (self->asked_at && g_get_real_time () - self->asked_at < STALE_US))
    return;
  sw_updates_check (self, FALSE);
}

static gboolean
on_tick (gpointer data)
{
  sw_updates_check_if_stale (data);
  return G_SOURCE_CONTINUE;
}

/* the wall clock's microseconds when `path` last changed, 0 when there is no such file */
static gint64
changed_at (const char *path)
{
  GStatBuf st;

  if (g_stat (path, &st) != 0)
    return 0;
  return (gint64) st.st_mtim.tv_sec * G_USEC_PER_SEC + st.st_mtim.tv_nsec / 1000;
}

void
sw_updates_mark_seen (SwUpdates *self)
{
  g_autoptr (GPtrArray) list = NULL;
  g_autoptr (GHashTable) suggested = NULL;
  g_autofree char *path = NULL;
  g_autoptr (GError) error = NULL;
  GApplication *app = g_application_get_default ();
  gint64 changed;

  if (!self->checked)
    return;
  path = sw_suggested_path ();
  changed = changed_at (path);
  /* The timer's check wrote the file after this list came: the store may have newer versions than the list, and
   * marking the list would take them back (the timer would suggest them again). A new check's answer is marked when
   * it comes, as Mine shows it. Once for each change of the file: a check that fails does not ask again. */
  if (changed > self->answered_at && changed != self->saved_at)
    {
      if (changed != self->refreshed_for && !self->checking)
        {
          self->refreshed_for = changed;
          sw_updates_check (self, FALSE);
        }
      return;
    }
  /* the list is on the screen: the notification about it has nothing more to say */
  if (app && g_application_get_is_registered (app) && !g_application_get_is_remote (app))
    g_application_withdraw_notification (app, SW_CHECK_NOTIFICATION_ID);
  list = sw_updates_list (self);
  /* as the timer's check keeps them: the System update too */
  if (self->system)
    g_ptr_array_insert (list, 0, self->system);
  suggested = sw_suggested_load (path);
  if (!sw_suggested_replace (suggested, list))
    return;
  if (sw_suggested_save (suggested, path, &error))
    self->saved_at = changed_at (path);
  else
    g_warning ("could not keep the updates suggested: %s", error->message);
}

static gboolean
on_recheck (gpointer data)
{
  SwUpdates *self = data;

  self->recheck = 0;
  sw_updates_check (self, FALSE);
  return G_SOURCE_REMOVE;
}

static void
on_installed_changed (SwInstaller *installer, const char *package, SwUpdates *self)
{
  /* the installed list (not a job's progress) changed: after a while, in case more follows; not while the System
   * update replaces package after package (it is asked once that ends) */
  if (package || sw_installer_system_busy (installer))
    return;
  if (self->checked || self->has_error)
    {
      g_clear_handle_id (&self->recheck, g_source_remove);
      self->recheck = g_timeout_add (RECHECK_MS, on_recheck, self);
    }
  else if (!self->checking)
    /* the list's first reading: the check at start */
    sw_updates_check (self, FALSE);
}

static void
on_package_changed (SwInstaller *installer, const char *package, const char *old, const char *now, SwUpdates *self)
{
  JsonObject *entry = g_hash_table_lookup (self->entries, package);

  /* updated (or removed): no longer an update until the store says it is */
  if (entry && g_strcmp0 (now, sw_json_string (entry, "installed_version")))
    {
      g_hash_table_remove (self->entries, package);
      g_signal_emit (self, changed_signal, 0);
    }
  /* the same for the System update, when one of its packages moved without it (while it runs, it ends first) */
  if (self->system && !sw_installer_system_busy (installer) && sw_check_system_moved (self->system, package, now))
    {
      g_clear_pointer (&self->system, json_object_unref);
      g_signal_emit (self, changed_signal, 0);
    }
}

/* whether the System update's entry was made for versions the phone no longer has */
static gboolean
system_stale (SwUpdates *self, SwInstaller *installer)
{
  JsonArray *packages = sw_json_array (self->system, "packages");

  for (guint i = 0; packages && i < json_array_get_length (packages); i++)
    {
      const char *package = sw_json_string (sw_json_array_object (packages, i), "package");

      if (sw_check_system_moved (self->system, package, sw_installer_get_installed (installer, package)))
        return TRUE;
    }
  return FALSE;
}

/* the System update ended (or was learnt at start, ended already): what is left to update now */
static void
on_system_changed (SwInstaller *installer, SwUpdates *self)
{
  const SwSystem *system = sw_installer_get_system (installer);

  if (system->phase == SW_SYSTEM_DONE || system->phase == SW_SYSTEM_REFUSED || system->phase == SW_SYSTEM_FAILED)
    {
      if (self->system_ended)
        return;
      self->system_ended = TRUE;
      /* installed: its entry goes now, not at the next answer (with no restart to offer, it would show Update
       * again until then); one the store made after it stays */
      if (system->phase == SW_SYSTEM_DONE && self->system && system_stale (self, installer))
        {
          g_clear_pointer (&self->system, json_object_unref);
          g_signal_emit (self, changed_signal, 0);
        }
      g_clear_handle_id (&self->recheck, g_source_remove);
      self->recheck = g_timeout_add (RECHECK_MS, on_recheck, self);
    }
  else
    self->system_ended = FALSE;
}

JsonObject *
sw_updates_get (SwUpdates *self, const char *package)
{
  return package ? g_hash_table_lookup (self->entries, package) : NULL;
}

JsonObject *
sw_updates_get_system (SwUpdates *self)
{
  return self->system;
}

gboolean
sw_updates_in_system (SwUpdates *self, const char *package)
{
  return sw_check_system_has (self->system, package);
}

gboolean
sw_updates_needs_system (SwUpdates *self, const char *package)
{
  return sw_json_bool (sw_updates_get (self, package), "needs_system_update", FALSE);
}

static int
by_name (gconstpointer a, gconstpointer b)
{
  JsonObject *x = *(JsonObject **) a, *y = *(JsonObject **) b;

  return g_utf8_collate (sw_json_string (sw_json_object (x, "app"), "name") ?: "",
                         sw_json_string (sw_json_object (y, "app"), "name") ?: "");
}

GPtrArray *
sw_updates_list (SwUpdates *self)
{
  GPtrArray *list = g_ptr_array_new ();
  GHashTableIter iter;
  gpointer entry;

  g_hash_table_iter_init (&iter, self->entries);
  while (g_hash_table_iter_next (&iter, NULL, &entry))
    g_ptr_array_add (list, entry);
  g_ptr_array_sort (list, by_name);
  return list;
}

gboolean
sw_updates_is_checking (SwUpdates *self)
{
  return self->checking;
}

const SwApiError *
sw_updates_get_error (SwUpdates *self)
{
  return self->has_error ? &self->error : NULL;
}

gboolean
sw_updates_has_checked (SwUpdates *self)
{
  return self->checked;
}

static void
sw_updates_class_init (SwUpdatesClass *klass)
{
  changed_signal = g_signal_new ("changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                 G_TYPE_NONE, 0);
}

static void
sw_updates_init (SwUpdates *self)
{
  GSettingsSchema *schema = g_settings_schema_source_lookup (g_settings_schema_source_get_default (),
                                                             "vibeos.Software", TRUE);

  self->entries = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) json_object_unref);
  self->cancellable = g_cancellable_new ();
  if (schema)
    {
      self->settings = g_settings_new ("vibeos.Software");
      g_settings_schema_unref (schema);
    }
  g_signal_connect (sw_installer_get_default (), "changed", G_CALLBACK (on_installed_changed), self);
  g_signal_connect (sw_installer_get_default (), "package-changed", G_CALLBACK (on_package_changed), self);
  g_signal_connect (sw_installer_get_default (), "system-changed", G_CALLBACK (on_system_changed), self);
  self->tick = g_timeout_add_seconds (TICK_S, on_tick, self);
  sw_api_when_network_known (on_network_known, self);
}

SwUpdates *
sw_updates_get_default (void)
{
  static SwUpdates *updates;

  if (!updates)
    updates = g_object_new (SW_TYPE_UPDATES, NULL);
  return updates;
}
