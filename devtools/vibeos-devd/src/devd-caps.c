#include "devd-caps.h"

#include <gio/gio.h>
#include <string.h>

/* A phone's numbers (docs/developer/architecture.md, A8), for a phone of 4 GB: room for a project several times the
 * template's, and well under what the session needs to stay up. A build gets a fifth of the processor when the rest
 * of the phone wants it, and all of it when nothing else does. */
#define DEFAULT_MEMORY_MAX  "1536M"
#define DEFAULT_SWAP_MAX    "512M"
#define DEFAULT_TASKS_MAX   "256"
#define DEFAULT_CPU_WEIGHT  "20"          /* the user's other programs have 100 */

gboolean
devd_caps_enabled (void)
{
  const char *mode = g_getenv ("VIBEOS_DEVD_CAPS");

  return !mode || strcmp (mode, "off") != 0;
}

static char *
systemd_run (void)
{
  if (g_file_test ("/usr/bin/systemd-run", G_FILE_TEST_IS_EXECUTABLE))
    return g_strdup ("/usr/bin/systemd-run");
  return g_find_program_in_path ("systemd-run");
}

/* The user's systemd as systemd-run --user reaches it: its private socket, or the session bus. Its own cgroup, or
 * NULL with the reason. */
static char *
user_manager_cgroup (GError **error)
{
  const char *runtime = g_getenv ("XDG_RUNTIME_DIR");
  g_autoptr (GDBusConnection) bus = NULL;
  g_autoptr (GVariant) reply = NULL;
  g_autoptr (GVariant) value = NULL;
  const char *destination = NULL;

  if (runtime && *runtime) {
    g_autofree char *path = g_build_filename (runtime, "systemd", "private", NULL);

    if (g_file_test (path, G_FILE_TEST_EXISTS)) {
      g_autofree char *escaped = g_dbus_address_escape_value (path);
      g_autofree char *address = g_strconcat ("unix:path=", escaped, NULL);

      bus = g_dbus_connection_new_for_address_sync (address, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT, NULL,
                                                    NULL, NULL);
    }
  }
  if (!bus) {
    g_autoptr (GVariant) owned = NULL;
    gboolean has = FALSE;

    /* (not activated: only one that is running counts) */
    bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, NULL);
    if (bus)
      owned = g_dbus_connection_call_sync (bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                           "org.freedesktop.DBus", "NameHasOwner",
                                           g_variant_new ("(s)", "org.freedesktop.systemd1"), G_VARIANT_TYPE ("(b)"),
                                           G_DBUS_CALL_FLAGS_NONE, 2000, NULL, NULL);
    if (owned)
      g_variant_get (owned, "(b)", &has);
    if (!has) {
      g_set_error_literal (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "there is no systemd user manager");
      return NULL;
    }
    destination = "org.freedesktop.systemd1";
  }
  reply = g_dbus_connection_call_sync (bus, destination, "/org/freedesktop/systemd1",
                                       "org.freedesktop.DBus.Properties", "Get",
                                       g_variant_new ("(ss)", "org.freedesktop.systemd1.Manager", "ControlGroup"),
                                       G_VARIANT_TYPE ("(v)"), G_DBUS_CALL_FLAGS_NONE, 2000, NULL, NULL);
  if (!reply) {
    g_set_error_literal (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "the systemd user manager does not answer");
    return NULL;
  }
  g_variant_get (reply, "(v)", &value);
  if (!g_variant_is_of_type (value, G_VARIANT_TYPE_STRING) || g_variant_get_string (value, NULL)[0] != '/') {
    g_set_error_literal (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "the systemd user manager has no cgroup");
    return NULL;
  }
  return g_variant_dup_string (value, NULL);
}

/* whether the user manager can apply each cap: the cgroup v2 controllers it was given (Debian's user@.service
 * delegates pids, memory and cpu). Without one, systemd would take the limit and not apply it. */
static gboolean
controllers_ok (const char *cgroup, GError **error)
{
  g_autofree char *path = g_build_filename ("/sys/fs/cgroup", cgroup, "cgroup.controllers", NULL);
  g_autofree char *text = NULL;
  g_auto (GStrv) have = NULL;
  static const char *const needed[] = { "memory", "pids", "cpu", NULL };

  if (!g_file_get_contents (path, &text, NULL, NULL)) {
    g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "cannot read %s (no cgroup v2?)", path);
    return FALSE;
  }
  have = g_strsplit_set (g_strstrip (text), " \n", -1);
  for (int i = 0; needed[i]; i++)
    if (!g_strv_contains ((const char *const *) have, needed[i])) {
      g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                   "the systemd user manager was not given the %s controller", needed[i]);
      return FALSE;
    }
  return TRUE;
}

static gboolean
available (GError **error)
{
  g_autofree char *run = systemd_run ();
  g_autofree char *cgroup = NULL;

  if (!run) {
    g_set_error_literal (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "systemd-run is not installed");
    return FALSE;
  }
  cgroup = user_manager_cgroup (error);
  return cgroup && controllers_ok (cgroup, error);
}

const char *
devd_caps_state (void)
{
  if (!devd_caps_enabled ())
    return "off";
  return available (NULL) ? "on" : "missing";
}

gboolean
devd_caps_check (GError **error)
{
  g_autoptr (GError) why = NULL;

  if (!devd_caps_enabled () || available (&why))
    return TRUE;
  g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
               "the resource limits for builds cannot be applied (%s): nothing is run without them. Run vibeos-devd "
               "in a session with systemd's user manager, or start it with VIBEOS_DEVD_CAPS=off",
               why->message);
  return FALSE;
}

/* a limit from the environment, or the default: digits, and for sizes one of K, M, G, or "infinity" */
static const char *
limit (const char *name, const char *fallback, gboolean size, GError **error)
{
  const char *v = g_getenv (name);
  gsize n;

  if (!v || !*v)
    return fallback;
  if (size && !strcmp (v, "infinity"))
    return v;
  n = strspn (v, "0123456789");
  if (n > 0 && n < 16 && (v[n] == '\0' || (size && strchr ("KMG", v[n]) && v[n + 1] == '\0')))
    return v;
  g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "%s=%s is not a limit", name, v);
  return NULL;
}

char **
devd_caps_wrap (char **argv, const char *description, GError **error)
{
  g_autofree char *run = NULL;
  const char *memory, *swap, *tasks, *weight;
  GPtrArray *out;

  if (!devd_caps_enabled ())
    return g_strdupv (argv);
  if (!devd_caps_check (error))
    return NULL;
  if (!(memory = limit ("VIBEOS_DEVD_MEMORY_MAX", DEFAULT_MEMORY_MAX, TRUE, error)) ||
      !(swap = limit ("VIBEOS_DEVD_SWAP_MAX", DEFAULT_SWAP_MAX, TRUE, error)) ||
      !(tasks = limit ("VIBEOS_DEVD_TASKS_MAX", DEFAULT_TASKS_MAX, FALSE, error)) ||
      !(weight = limit ("VIBEOS_DEVD_CPU_WEIGHT", DEFAULT_CPU_WEIGHT, FALSE, error)))
    return NULL;
  run = systemd_run ();

  /* systemd-run makes the scope with its own process in it and then becomes the command: the process devd started
   * (its pid, its process group) is the command's, and nothing of it runs before it is in the scope. A scope that
   * cannot be made ends systemd-run with a message, and the command never runs. */
  out = g_ptr_array_new ();
  g_ptr_array_add (out, g_steal_pointer (&run));
  g_ptr_array_add (out, g_strdup ("--user"));
  g_ptr_array_add (out, g_strdup ("--scope"));
  g_ptr_array_add (out, g_strdup ("--quiet"));
  g_ptr_array_add (out, g_strdup ("--collect"));
  g_ptr_array_add (out, g_strdup_printf ("--description=%s", description));
  g_ptr_array_add (out, g_strdup_printf ("--property=MemoryMax=%s", memory));
  g_ptr_array_add (out, g_strdup_printf ("--property=MemorySwapMax=%s", swap));
  g_ptr_array_add (out, g_strdup_printf ("--property=TasksMax=%s", tasks));
  g_ptr_array_add (out, g_strdup_printf ("--property=CPUWeight=%s", weight));
  g_ptr_array_add (out, g_strdup ("--"));
  for (int i = 0; argv[i]; i++)
    g_ptr_array_add (out, g_strdup (argv[i]));
  g_ptr_array_add (out, NULL);
  return (char **) g_ptr_array_free (out, FALSE);
}
