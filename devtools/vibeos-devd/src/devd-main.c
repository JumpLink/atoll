/* vibeos-devd: the local development daemon (docs/developer/architecture.md). It is D-Bus activated by the first
 * call and leaves after a few idle minutes (VIBEOS_DEVD_IDLE, seconds; 0: never). */
#include "devd-db.h"
#include "devd-dbus.h"
#include "devd-jobs.h"
#include "devd-paths.h"

#include <glib-unix.h>
#include <glib/gstdio.h>
#include <stdlib.h>

#define DEFAULT_IDLE_S 300

static GMainLoop *loop;
static guint idle_id;
static int exit_code;

static gboolean
on_idle (gpointer data)
{
  if (devd_jobs_active ())
    return G_SOURCE_CONTINUE;
  idle_id = 0;
  g_main_loop_quit (loop);
  return G_SOURCE_REMOVE;
}

static void
activity (void)
{
  const char *env = g_getenv ("VIBEOS_DEVD_IDLE");
  int idle = env ? atoi (env) : DEFAULT_IDLE_S;

  if (idle_id)
    g_source_remove (idle_id);
  idle_id = idle > 0 ? g_timeout_add_seconds (idle, on_idle, NULL) : 0;
}

static gboolean
on_signal (gpointer data)
{
  g_main_loop_quit (loop);
  return G_SOURCE_REMOVE;
}

static void
on_bus_acquired (GDBusConnection *bus, const char *name, gpointer data)
{
  GError *error = NULL;

  if (!devd_dbus_register (bus, activity, &error)) {
    g_printerr ("vibeos-devd: %s\n", error->message);
    g_error_free (error);
    exit_code = 1;
    g_main_loop_quit (loop);
  }
}

static void
on_name_lost (GDBusConnection *bus, const char *name, gpointer data)
{
  g_printerr ("vibeos-devd: cannot own %s on the session bus (is it running already?)\n", name);
  exit_code = 1;
  g_main_loop_quit (loop);
}

int
main (int argc, char **argv)
{
  g_autofree char *state = devd_state_dir ();
  g_autofree char *logs = devd_logs_dir ();
  g_autofree char *db_path = g_build_filename (state, "devd.db", NULL);
  GError *error = NULL;
  guint owner;

  if (g_mkdir_with_parents (logs, 0700) != 0) {
    g_printerr ("vibeos-devd: cannot make %s\n", logs);
    return 1;
  }
  if (!devd_db_open (db_path, &error)) {
    g_printerr ("vibeos-devd: %s\n", error->message);
    return 1;
  }
  if (devd_db_recover ())
    g_message ("vibeos-devd: jobs the last run left unfinished were marked failed");
  devd_jobs_init (devd_dbus_job_events (), NULL);

  loop = g_main_loop_new (NULL, FALSE);
  g_unix_signal_add (SIGTERM, on_signal, NULL);
  g_unix_signal_add (SIGINT, on_signal, NULL);
  owner = g_bus_own_name (G_BUS_TYPE_SESSION, "vibeos.Devd", G_BUS_NAME_OWNER_FLAGS_NONE, on_bus_acquired, NULL,
                          on_name_lost, NULL, NULL);
  activity ();
  g_main_loop_run (loop);

  devd_jobs_shutdown ();
  devd_dbus_unregister ();
  g_bus_unown_name (owner);
  devd_db_close ();
  g_main_loop_unref (loop);
  return exit_code;
}
