/* The coding agents' profiles (devd-profiles.h) */
#include "devd-profiles.h"
#include "devd-paths.h"

#include <errno.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define GROUP        "Profile"
#define MAX_PROFILES 64

void
devd_profile_free (DevdProfile *p)
{
  if (!p)
    return;
  g_free (p->id);
  g_free (p->name);
  g_free (p->agent);
  g_free (p->provider);
  g_free (p->model);
  g_free (p->disclosure);
  g_free (p->install);
  g_free (p->sign_in);
  g_free (p->program);
  g_strfreev (p->places);
  g_strfreev (p->program_dirs);
  g_strfreev (p->arguments);
  g_strfreev (p->continue_arguments);
  g_strfreev (p->config_dirs);
  g_strfreev (p->environment);
  g_free (p);
}

static gboolean
id_ok (const char *id)
{
  if (!id || !*id || strlen (id) > 64)
    return FALSE;
  for (const char *c = id; *c; c++)
    if (!(g_ascii_islower (*c) || g_ascii_isdigit (*c) || *c == '-'))
      return FALSE;
  return TRUE;
}

/* an absolute path written out: no "." or ".." or empty parts */
static gboolean
plain_path (const char *path)
{
  g_auto (GStrv) parts = NULL;

  if (!path || path[0] != '/' || !path[1] || g_str_has_suffix (path, "/") || strlen (path) > 1024)
    return FALSE;
  for (const char *c = path; *c; c++)
    if ((guchar) *c < 0x20 || *c == 0x7f)
      return FALSE;
  parts = g_strsplit (path + 1, "/", -1);
  for (int i = 0; parts[i]; i++)
    if (!*parts[i] || !strcmp (parts[i], ".") || !strcmp (parts[i], ".."))
      return FALSE;
  return TRUE;
}

/* "~/x" as the home's x; an absolute path as it is (`home_only`: refused); NULL when it is neither or not plain */
static char *
expand (const char *path, gboolean home_only)
{
  g_autofree char *out = NULL;

  if (g_str_has_prefix (path, "~/"))
    out = g_build_filename (g_get_home_dir (), path + 2, NULL);
  else if (!home_only && path[0] == '/')
    out = g_strdup (path);
  return out && plain_path (out) ? g_steal_pointer (&out) : NULL;
}

static gboolean
overlaps (const char *a, const char *b)
{
  gsize la = strlen (a), lb = strlen (b);

  if (la == lb)
    return !strcmp (a, b);
  if (la < lb)
    return !strncmp (a, b, la) && b[la] == '/';
  return !strncmp (a, b, lb) && a[lb] == '/';
}

/* what no profile's directory may be, hold or be in: the user's keys and keyrings, and vibeos-devd's own files (its
 * projects, which only a session's own is bound of; its state, with the packages; its build directories) */
static GPtrArray *
protected_dirs (void)
{
  static const char *const in_home[] = {
    ".ssh", ".gnupg", ".pki", ".password-store", ".local/share/keyrings", ".config/dconf", ".mozilla",
    ".local/share/vibeos", ".local/state/vibeos", ".cache/vibeos", ".config/vibeos", NULL,
  };
  GPtrArray *dirs = g_ptr_array_new_with_free_func (g_free);
  g_autofree char *build = devd_build_dir ("x");
  g_autofree char *builds = g_path_get_dirname (build);

  for (guint i = 0; in_home[i]; i++)
    g_ptr_array_add (dirs, g_build_filename (g_get_home_dir (), in_home[i], NULL));
  g_ptr_array_add (dirs, devd_projects_dir ());
  g_ptr_array_add (dirs, devd_state_dir ());
  g_ptr_array_add (dirs, g_path_get_dirname (builds));
  return dirs;
}

/* a directory a session may have of the user's: not the home, nor what holds or is in a protected one */
static gboolean
dir_allowed (const char *dir, GPtrArray *protected, char **why)
{
  if (overlaps (dir, g_get_home_dir ()) && strlen (dir) <= strlen (g_get_home_dir ())) {
    *why = g_strdup_printf ("%s is the home or holds it", dir);
    return FALSE;
  }
  for (guint i = 0; i < protected->len; i++)
    if (overlaps (dir, protected->pdata[i])) {
      *why = g_strdup_printf ("%s is, holds or is in %s", dir, (char *) protected->pdata[i]);
      return FALSE;
    }
  return TRUE;
}

static gboolean
name_ok (const char *name)
{
  static const char *const own[] = { "HOME", "USER", "LOGNAME", "SHELL", "PATH", "TMPDIR", NULL };
  static const char *const secret[] = { "KEY", "TOKEN", "SECRET", "PASSWORD", "PASSWD", "CREDENTIAL", "COOKIE", NULL };

  if (!*name || g_ascii_isdigit (*name) || strlen (name) > 128)
    return FALSE;
  for (const char *c = name; *c; c++)
    if (!(g_ascii_isupper (*c) || g_ascii_isdigit (*c) || *c == '_'))
      return FALSE;
  if (g_strv_contains (own, name) || g_str_has_prefix (name, "DBUS_") || g_str_has_prefix (name, "LD_"))
    return FALSE;
  for (guint i = 0; secret[i]; i++)
    if (strstr (name, secret[i]))
      return FALSE;
  return TRUE;
}

/* arguments: exactly one that is {prompt}, and no other that has it */
static gboolean
arguments_ok (char **args, char **why)
{
  guint prompts = 0;

  for (guint i = 0; args && args[i]; i++) {
    if (!strcmp (args[i], "{prompt}"))
      prompts++;
    else if (strstr (args[i], "{prompt}")) {
      *why = g_strdup_printf ("\"%s\": {prompt} is an argument of its own", args[i]);
      return FALSE;
    }
  }
  if (prompts != 1) {
    *why = g_strdup ("the arguments have {prompt} once, as an argument of its own");
    return FALSE;
  }
  return TRUE;
}

static char *
string (GKeyFile *k, const char *key, gboolean localized, GError **error)
{
  char *s = localized ? g_key_file_get_locale_string (k, GROUP, key, NULL, error)
                      : g_key_file_get_string (k, GROUP, key, error);

  if (s && (!*s || !g_utf8_validate (s, -1, NULL) || strlen (s) > 4096)) {
    g_set_error (error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_INVALID_VALUE, "%s is empty or not text", key);
    g_clear_pointer (&s, g_free);
  }
  return s;
}

static char **
list (GKeyFile *k, const char *key)
{
  char **l = g_key_file_get_string_list (k, GROUP, key, NULL, NULL);

  return l ? l : g_new0 (char *, 1);
}

/* the paths of `key`, expanded; FALSE when one is not a path */
static gboolean
paths (GKeyFile *k, const char *key, gboolean home_only, char ***out, char **why)
{
  g_auto (GStrv) raw = list (k, key);
  GPtrArray *a = g_ptr_array_new_with_free_func (g_free);

  for (guint i = 0; raw[i]; i++) {
    char *p = expand (raw[i], home_only);

    if (!p) {
      *why = g_strdup_printf ("%s: %s is not a path %s", key, raw[i], home_only ? "under ~/" : "(~/ or absolute)");
      g_ptr_array_unref (a);
      return FALSE;
    }
    g_ptr_array_add (a, p);
  }
  g_ptr_array_add (a, NULL);
  *out = (char **) g_ptr_array_free (a, FALSE);
  return TRUE;
}

static gboolean
uses (char **items, const char *token)
{
  for (guint i = 0; items && items[i]; i++)
    if (strstr (items[i], token))
      return TRUE;
  return FALSE;
}

static DevdProfile *
load_one (const char *file, const char *id, char **why)
{
  g_autoptr (GKeyFile) k = g_key_file_new ();
  g_autoptr (DevdProfile) p = g_new0 (DevdProfile, 1);
  g_autoptr (GPtrArray) protected = protected_dirs ();
  g_autoptr (GError) error = NULL;
  struct { char **field; const char *key; gboolean localized; } strings[] = {
    { &p->name, "Name", TRUE }, { &p->agent, "Agent", FALSE }, { &p->provider, "Provider", FALSE },
    { &p->disclosure, "Disclosure", TRUE }, { &p->install, "Install", TRUE }, { &p->sign_in, "SignIn", TRUE },
    { &p->program, "Program", FALSE },
  };

  if (!g_key_file_load_from_file (k, file, G_KEY_FILE_NONE, &error)) {
    *why = g_strdup (error->message);
    return NULL;
  }
  p->id = g_strdup (id);
  for (guint i = 0; i < G_N_ELEMENTS (strings); i++)
    if (!(*strings[i].field = string (k, strings[i].key, strings[i].localized, &error))) {
      *why = g_strdup_printf ("%s: %s", strings[i].key, error->message);
      return NULL;
    }
  p->model = g_key_file_get_string (k, GROUP, "Model", NULL);
  if (!p->model)
    p->model = g_strdup ("");
  for (const char *c = p->program; *c; c++)
    if (!(g_ascii_isalnum (*c) || strchr ("._+-", *c)) || p->program[0] == '.' || p->program[0] == '-') {
      *why = g_strdup_printf ("Program: %s is not a program's name", p->program);
      return NULL;
    }
  if (!paths (k, "Places", FALSE, &p->places, why) || !paths (k, "ProgramDirs", FALSE, &p->program_dirs, why) ||
      !paths (k, "ConfigDirs", TRUE, &p->config_dirs, why))
    return NULL;
  for (guint i = 0; p->config_dirs[i]; i++)
    if (!dir_allowed (p->config_dirs[i], protected, why))
      return NULL;
  for (guint i = 0; p->program_dirs[i]; i++)
    if (!dir_allowed (p->program_dirs[i], protected, why))
      return NULL;
  p->arguments = g_key_file_get_string_list (k, GROUP, "Arguments", NULL, NULL);
  if (!arguments_ok (p->arguments, why))
    return NULL;
  p->continue_arguments = g_key_file_get_string_list (k, GROUP, "ContinueArguments", NULL, NULL);
  if (p->continue_arguments && !arguments_ok (p->continue_arguments, why))
    return NULL;
  p->environment = list (k, "Environment");
  for (guint i = 0; p->environment[i]; i++) {
    const char *eq = strchr (p->environment[i], '=');
    g_autofree char *name = eq ? g_strndup (p->environment[i], eq - p->environment[i]) : NULL;

    if (!name || !name_ok (name) || strstr (eq, "{prompt}")) {
      *why = g_strdup_printf ("Environment: %s is not a setting a profile may have (a name of A-Z, 0-9 and _, not "
                              "the sandbox's own, nothing that looks like a key, token, secret or password)",
                              name ? name : p->environment[i]);
      return NULL;
    }
  }
  if (!*p->model && (uses (p->arguments, "{model}") || uses (p->continue_arguments, "{model}") ||
                     uses (p->environment, "{model}"))) {
    *why = g_strdup ("{model} is used and Model is empty");
    return NULL;
  }
  return g_steal_pointer (&p);
}

static int
by_id (gconstpointer a, gconstpointer b)
{
  return strcmp ((*(DevdProfile **) a)->id, (*(DevdProfile **) b)->id);
}

GPtrArray *
devd_profiles_load (void)
{
  g_autofree char *dir = devd_agents_dir ();
  g_autoptr (GDir) d = g_dir_open (dir, 0, NULL);
  GPtrArray *all = g_ptr_array_new_with_free_func ((GDestroyNotify) devd_profile_free);
  const char *name;

  while (d && (name = g_dir_read_name (d)) && all->len < MAX_PROFILES) {
    g_autofree char *id = NULL;
    g_autofree char *file = NULL;
    g_autofree char *why = NULL;
    DevdProfile *p;
    GStatBuf st;

    if (!g_str_has_suffix (name, ".profile"))
      continue;
    id = g_strndup (name, strlen (name) - strlen (".profile"));
    file = g_build_filename (dir, name, NULL);
    if (!id_ok (id) || g_lstat (file, &st) != 0 || !S_ISREG (st.st_mode) || st.st_size > 64 * 1024) {
      g_message ("agent profile %s: not a profile (its name is a-z, 0-9 and -, a plain file of at most 64 KiB)", file);
      continue;
    }
    if (!(p = load_one (file, id, &why))) {
      static GHashTable *told;   /* (once for each file as it is) */
      g_autofree char *key = g_strdup_printf ("%s:%" G_GINT64_FORMAT, file, (gint64) st.st_mtime);

      if (!told)
        told = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
      if (g_hash_table_size (told) < 1024 && g_hash_table_add (told, g_steal_pointer (&key)))
        g_message ("agent profile %s is left out: %s", file, why);
      continue;
    }
    g_ptr_array_add (all, p);
  }
  g_ptr_array_sort (all, by_id);
  return all;
}

DevdProfile *
devd_profile_get (const char *id, GError **error)
{
  g_autoptr (GPtrArray) all = NULL;

  if (id_ok (id)) {
    all = devd_profiles_load ();
    for (guint i = 0; i < all->len; i++)
      if (!strcmp (((DevdProfile *) all->pdata[i])->id, id))
        return g_ptr_array_steal_index (all, i);
  }
  g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FILE_NOT_FOUND, "there is no coding agent \"%s\"", id);
  return NULL;
}

/* the real path of `path` when it is a program (a regular, executable file) */
static char *
real_program (const char *path)
{
  char *real = realpath (path, NULL);
  struct stat st;

  if (real && stat (real, &st) == 0 && S_ISREG (st.st_mode) && access (real, X_OK) == 0 && plain_path (real)) {
    char *out = g_strdup (real);

    free (real);
    return out;
  }
  free (real);
  return NULL;
}

char *
devd_profile_find (const DevdProfile *p)
{
  g_autofree char *on_path = g_find_program_in_path (p->program);
  char *found = on_path && g_path_is_absolute (on_path) ? real_program (on_path) : NULL;

  for (guint i = 0; !found && p->places[i]; i++)
    found = real_program (p->places[i]);
  return found;
}

static gboolean
system_path (const char *path)
{
  return g_str_has_prefix (path, "/usr/") || g_str_has_prefix (path, "/opt/");
}

GPtrArray *
devd_profile_program_binds (const DevdProfile *p, const char *program)
{
  GPtrArray *binds = g_ptr_array_new_with_free_func (g_free);
  g_autoptr (GPtrArray) protected = protected_dirs ();
  const char *nm;

  if (system_path (program))
    return binds;
  g_ptr_array_add (binds, g_strdup (program));
  /* a program of npm's: its package, and the platform packages beside it, are in the same node_modules */
  if ((nm = strstr (program, "/node_modules/"))) {
    g_autofree char *dir = g_strndup (program, nm - program + strlen ("/node_modules"));
    g_autofree char *why = NULL;

    if (dir_allowed (dir, protected, &why))
      g_ptr_array_add (binds, g_steal_pointer (&dir));
  }
  for (guint i = 0; p->program_dirs[i]; i++)
    if (!system_path (p->program_dirs[i]) && g_file_test (p->program_dirs[i], G_FILE_TEST_IS_DIR) &&
        !g_file_test (p->program_dirs[i], G_FILE_TEST_IS_SYMLINK))
      g_ptr_array_add (binds, g_strdup (p->program_dirs[i]));
  return binds;
}

static char *
fill (const char *item, const char *mcp_server, const char *model)
{
  g_autoptr (GString) s = g_string_new (item);

  g_string_replace (s, "{mcp-server}", mcp_server, 0);
  g_string_replace (s, "{model}", model, 0);
  return g_string_free (g_steal_pointer (&s), FALSE);
}

char **
devd_profile_command (const DevdProfile *p, const char *program, const char *prompt, const char *mcp_server,
                      gboolean continue_)
{
  char **args = continue_ ? p->continue_arguments : p->arguments;
  GPtrArray *argv;

  if (!args)
    return NULL;
  argv = g_ptr_array_new ();
  g_ptr_array_add (argv, g_strdup (program));
  for (guint i = 0; args[i]; i++)
    g_ptr_array_add (argv, !strcmp (args[i], "{prompt}") ? g_strdup (prompt) : fill (args[i], mcp_server, p->model));
  g_ptr_array_add (argv, NULL);
  return (char **) g_ptr_array_free (argv, FALSE);
}

char **
devd_profile_environment (const DevdProfile *p, const char *mcp_server)
{
  GPtrArray *env = g_ptr_array_new ();

  for (guint i = 0; p->environment[i]; i++)
    g_ptr_array_add (env, fill (p->environment[i], mcp_server, p->model));
  g_ptr_array_add (env, NULL);
  return (char **) g_ptr_array_free (env, FALSE);
}
