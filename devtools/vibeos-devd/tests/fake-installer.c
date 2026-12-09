/* A stand-in for App Installer (vibeos.Installer1, apps/installer/data/vibeos.Installer1.xml) on a test's private
 * session bus: InstallFile and Cancel, and the Progress and Finished signals sent to the caller alone, as App
 * Installer sends them. It installs nothing.
 *
 * FAKE_INSTALLER_RESULT: done (the default), refused, failed: what it finishes with after "asking"; hold: it waits at
 * "asking" until Cancel; vanish: it leaves the bus after answering. FAKE_INSTALLER_SPOOF=1: another connection sends
 * the caller a Finished "done" for the job first, which the caller must not believe. FAKE_INSTALLER_LOG: a file each
 * call is written to ("InstallFile <path> <size>", "Cancel <job>"). */
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

static const char xml[] =
  "<node>"
  "  <interface name='vibeos.Installer1'>"
  "    <method name='InstallFile'>"
  "      <arg name='path' type='s' direction='in'/>"
  "      <arg name='options' type='a{sv}' direction='in'/>"
  "      <arg name='job' type='u' direction='out'/>"
  "    </method>"
  "    <method name='Cancel'>"
  "      <arg name='job' type='u' direction='in'/>"
  "    </method>"
  "    <signal name='Progress'><arg name='job' type='u'/><arg name='percent' type='i'/><arg name='status' type='s'/>"
  "    </signal>"
  "    <signal name='Finished'><arg name='job' type='u'/><arg name='result' type='s'/><arg name='message' type='s'/>"
  "    </signal>"
  "  </interface>"
  "</node>";

typedef struct {
  guint  id;
  char  *caller;
} Job;

static GMainLoop *loop;
static GDBusConnection *bus;
static GHashTable *jobs;          /* id -> Job, until it has finished */
static guint next_id = 41;

static void
note (const char *fmt, ...) G_GNUC_PRINTF (1, 2);

static void
note (const char *fmt, ...)
{
  const char *path = g_getenv ("FAKE_INSTALLER_LOG");
  va_list ap;
  FILE *f;

  if (!path || !(f = fopen (path, "a")))
    return;
  va_start (ap, fmt);
  vfprintf (f, fmt, ap);
  va_end (ap);
  fputc ('\n', f);
  fclose (f);
}

static void
progress (Job *job, int percent, const char *status)
{
  g_dbus_connection_emit_signal (bus, job->caller, "/vibeos/Installer", "vibeos.Installer1", "Progress",
                                 g_variant_new ("(uis)", job->id, percent, status), NULL);
}

static void
finished (Job *job, const char *result, const char *message)
{
  g_dbus_connection_emit_signal (bus, job->caller, "/vibeos/Installer", "vibeos.Installer1", "Finished",
                                 g_variant_new ("(uss)", job->id, result, message), NULL);
  g_dbus_connection_flush_sync (bus, NULL, NULL);
}

static void
job_free (gpointer data)
{
  Job *job = data;

  g_free (job->caller);
  g_free (job);
}

static gboolean
on_answer (gpointer data)
{
  Job *job = g_hash_table_lookup (jobs, data);
  const char *result = g_getenv ("FAKE_INSTALLER_RESULT");

  if (!job)
    return G_SOURCE_REMOVE;      /* cancelled before */
  if (!result || !*result)
    result = "done";
  if (!strcmp (result, "hold"))
    return G_SOURCE_REMOVE;      /* until Cancel */
  if (!strcmp (result, "vanish")) {
    g_main_loop_quit (loop);
    return G_SOURCE_REMOVE;
  }
  if (!g_strcmp0 (g_getenv ("FAKE_INSTALLER_SPOOF"), "1")) {
    g_autoptr (GDBusConnection) other = g_dbus_connection_new_for_address_sync (
      g_getenv ("DBUS_SESSION_BUS_ADDRESS"),
      G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL, NULL);

    if (other) {
      g_dbus_connection_emit_signal (other, job->caller, "/vibeos/Installer", "vibeos.Installer1", "Finished",
                                     g_variant_new ("(uss)", job->id, "done", "spoofed"), NULL);
      g_dbus_connection_flush_sync (other, NULL, NULL);
    }
  }
  if (!strcmp (result, "done")) {
    progress (job, 50, "installing");
    finished (job, "done", "Installed");
  } else if (!strcmp (result, "refused")) {
    finished (job, "refused", "This package is not one App Installer installs");
  } else {
    finished (job, "failed", "The install failed");
  }
  g_hash_table_remove (jobs, data);
  return G_SOURCE_REMOVE;
}

static void
on_call (GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *method,
         GVariant *params, GDBusMethodInvocation *invocation, gpointer data)
{
  if (!strcmp (method, "InstallFile")) {
    const char *file;
    Job *job = g_new0 (Job, 1);
    GStatBuf st;

    g_variant_get (params, "(&s@a{sv})", &file, NULL);
    note ("InstallFile %s %lld", file, g_stat (file, &st) == 0 ? (long long) st.st_size : -1LL);
    job->id = next_id++;
    job->caller = g_strdup (sender);
    g_dbus_method_invocation_return_value (invocation, g_variant_new ("(u)", job->id));
    g_hash_table_insert (jobs, GUINT_TO_POINTER (job->id), job);
    progress (job, -1, "reading");
    progress (job, -1, "asking");
    g_timeout_add (200, on_answer, GUINT_TO_POINTER (job->id));
  } else {
    guint id;
    Job *job;

    g_variant_get (params, "(u)", &id);
    note ("Cancel %u", id);
    job = g_hash_table_lookup (jobs, GUINT_TO_POINTER (id));
    if (job && !strcmp (job->caller, sender)) {
      finished (job, "cancelled", "Cancelled");
      g_hash_table_remove (jobs, GUINT_TO_POINTER (id));
    }
    g_dbus_method_invocation_return_value (invocation, NULL);
  }
}

static void
on_lost (GDBusConnection *c, const char *name, gpointer data)
{
  g_printerr ("fake-installer: cannot own %s\n", name);
  g_main_loop_quit (loop);
}

int
main (void)
{
  static const GDBusInterfaceVTable vtable = { on_call, NULL, NULL, { 0 } };
  g_autoptr (GDBusNodeInfo) info = g_dbus_node_info_new_for_xml (xml, NULL);
  g_autoptr (GError) error = NULL;

  bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, &error);
  if (!bus) {
    g_printerr ("fake-installer: %s\n", error->message);
    return 1;
  }
  jobs = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, job_free);
  loop = g_main_loop_new (NULL, FALSE);
  g_dbus_connection_register_object (bus, "/vibeos/Installer", info->interfaces[0], &vtable, NULL, NULL, &error);
  g_bus_own_name_on_connection (bus, "vibeos.Installer", G_BUS_NAME_OWNER_FLAGS_NONE, NULL, on_lost, NULL, NULL);
  g_main_loop_run (loop);
  g_dbus_connection_flush_sync (bus, NULL, NULL);
  g_hash_table_unref (jobs);
  g_main_loop_unref (loop);
  g_object_unref (bus);
  return 0;
}
