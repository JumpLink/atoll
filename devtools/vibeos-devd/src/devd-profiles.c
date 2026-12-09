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
  g_free (p->install_what);
  g_free (p->install_from);
  g_strfreev (p->sign_in_domains);
  g_free (p->sign_in_code_pattern);
  g_free (p->program);
  g_strfreev (p->program_dirs);
  g_strfreev (p->installer);
  g_strfreev (p->sign_in_arguments);
  g_strfreev (p->signed_in);
  g_strfreev (p->arguments);
  g_strfreev (p->continue_arguments);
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

/* "~/x", x in the agent's home: "x" when it is a plain relative path, else NULL */
static char *
in_home (const char *path)
{
  g_autofree char *abs = NULL;

  if (!g_str_has_prefix (path, "~/"))
    return NULL;
  abs = g_strconcat ("/", path + 2, NULL);
  return plain_path (abs) ? g_strdup (path + 2) : NULL;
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

/* the paths of `key`, each ~/ in the agent's home, relative to it; FALSE when one is not */
static gboolean
paths (GKeyFile *k, const char *key, char ***out, char **why)
{
  g_auto (GStrv) raw = list (k, key);
  GPtrArray *a = g_ptr_array_new_with_free_func (g_free);

  for (guint i = 0; raw[i]; i++) {
    char *p = in_home (raw[i]);

    if (!p) {
      *why = g_strdup_printf ("%s: %s is not a path in the agent's home (~/…)", key, raw[i]);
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
  g_autoptr (GError) error = NULL;
  g_autofree char *program = NULL;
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
  if (!(program = in_home (p->program))) {
    *why = g_strdup_printf ("Program: %s is not a path in the agent's home (~/…)", p->program);
    return NULL;
  }
  g_free (p->program);
  p->program = g_steal_pointer (&program);
  if (!paths (k, "ProgramDirs", &p->program_dirs, why) || !paths (k, "SignedIn", &p->signed_in, why))
    return NULL;
  p->installer = g_key_file_get_string_list (k, GROUP, "Installer", NULL, NULL);
  if (p->installer && (!p->installer[0] || !g_path_is_absolute (p->installer[0]))) {
    *why = g_strdup ("Installer: the command starts with a program's absolute path");
    return NULL;
  }
  for (guint i = 0; i < 2; i++) {
    const char *key = i ? "InstallFrom" : "InstallWhat";
    char **field = i ? &p->install_from : &p->install_what;

    g_clear_error (&error);
    if (!(*field = string (k, key, TRUE, &error))) {
      if (!g_error_matches (error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_KEY_NOT_FOUND)) {
        *why = g_strdup_printf ("%s: %s", key, error->message);
        return NULL;
      }
      *field = g_strdup ("");
    }
  }
  p->sign_in_domains = list (k, "SignInDomains");
  for (guint i = 0; p->sign_in_domains[i]; i++) {
    const char *d = p->sign_in_domains[i];

    for (const char *c = d; *c; c++)
      if (!(g_ascii_islower (*c) || g_ascii_isdigit (*c) || *c == '-' || *c == '.'))
        goto bad_domain;
    if (!*d || d[0] == '.' || g_str_has_suffix (d, ".") || !strchr (d, '.') || strstr (d, ".."))
      goto bad_domain;
    continue;
bad_domain:
    *why = g_strdup_printf ("SignInDomains: %s is not a host name", d);
    return NULL;
  }
  p->sign_in_code = g_key_file_get_boolean (k, GROUP, "SignInCode", NULL);
  p->sign_in_shows_code = g_key_file_get_boolean (k, GROUP, "SignInShowsCode", NULL);
  if (p->sign_in_shows_code) {
    g_autoptr (GRegex) re = NULL;

    p->sign_in_code_pattern = g_key_file_get_string (k, GROUP, "SignInCodePattern", NULL);
    if (!p->sign_in_code_pattern || !(re = g_regex_new (p->sign_in_code_pattern, G_REGEX_OPTIMIZE, 0, NULL)) ||
        g_regex_get_capture_count (re) < 1) {
      *why = g_strdup ("SignInShowsCode without a SignInCodePattern that has a group for the code");
      return NULL;
    }
  }
  p->sign_in_arguments = g_key_file_get_string_list (k, GROUP, "SignInArguments", NULL, NULL);
  if (p->sign_in_arguments && !p->signed_in[0]) {
    *why = g_strdup ("SignInArguments without SignedIn: devd could not tell that it is signed in");
    return NULL;
  }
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

#define MAX_LINKS 32

char *
devd_profile_resolve (const char *home, const char *path, gboolean program)
{
  const char *user_home = g_get_home_dir ();
  GQueue *rest = g_queue_new ();
  g_autoptr (GString) cur = g_string_new (home);
  char *found = NULL;
  g_auto (GStrv) parts = g_strsplit (path, "/", -1);
  guint links = 0;
  struct stat st;

  for (int i = 0; parts[i]; i++)
    g_queue_push_tail (rest, g_strdup (parts[i]));
  while (!g_queue_is_empty (rest)) {
    g_autofree char *part = g_queue_pop_head (rest);
    g_autofree char *next = NULL;
    char target[4096];
    ssize_t n;

    if (!*part || !strcmp (part, "."))
      continue;
    if (!strcmp (part, "..")) {
      char *slash = strrchr (cur->str, '/');

      if (cur->len <= strlen (home) || !slash)
        goto out;              /* above the agent's home */
      g_string_truncate (cur, slash - cur->str);
      continue;
    }
    next = g_strconcat (cur->str, "/", part, NULL);
    if (lstat (next, &st) != 0)
      goto out;
    if (!S_ISLNK (st.st_mode)) {
      g_string_assign (cur, next);
      continue;
    }
    if (++links > MAX_LINKS || (n = readlink (next, target, sizeof target - 1)) <= 0)
      goto out;
    target[n] = '\0';
    {
      g_auto (GStrv) tparts = NULL;
      const char *rel = target;

      if (target[0] == '/') {
        /* inside, the agent's home is at the user's home's path: a link there is to the agent's home */
        gsize hl = strlen (user_home);

        if (strncmp (target, user_home, hl) != 0 || (target[hl] != '/' && target[hl] != '\0'))
          goto out;
        rel = target + hl;
        g_string_assign (cur, home);
      }
      tparts = g_strsplit (rel, "/", -1);
      for (int i = g_strv_length (tparts) - 1; i >= 0; i--)
        g_queue_push_head (rest, g_strdup (tparts[i]));
    }
  }
  if (stat (cur->str, &st) == 0 && S_ISREG (st.st_mode) &&
      (program ? access (cur->str, X_OK) == 0 : st.st_size > 0))
    found = g_strdup (cur->str);
out:
  g_queue_free_full (rest, g_free);
  return found;
}

char *
devd_profile_installed (const DevdProfile *p, const char *home)
{
  return devd_profile_resolve (home, p->program, TRUE);
}

gboolean
devd_profile_signed_in (const DevdProfile *p, const char *home)
{
  for (guint i = 0; p->signed_in[i]; i++) {
    g_autofree char *f = devd_profile_resolve (home, p->signed_in[i], FALSE);

    if (f)
      return TRUE;
  }
  return FALSE;
}

gboolean
devd_profile_sign_in_link (const DevdProfile *p, const char *url)
{
  g_autofree char *host = NULL;
  const char *start, *end;

  if (!g_str_has_prefix (url, "https://"))
    return FALSE;
  start = url + strlen ("https://");
  end = start + strcspn (start, "/?#");
  if (memchr (start, '@', end - start))
    return FALSE;              /* "https://claude.ai:x@elsewhere": not claude.ai */
  if (memchr (start, ':', end - start))
    end = memchr (start, ':', end - start);
  host = g_ascii_strdown (start, end - start);
  for (guint i = 0; p->sign_in_domains[i]; i++) {
    const char *d = p->sign_in_domains[i];
    gsize hl = strlen (host), dl = strlen (d);

    if (!strcmp (host, d) || (hl > dl && host[hl - dl - 1] == '.' && !strcmp (host + hl - dl, d)))
      return TRUE;
  }
  return FALSE;
}

char **
devd_profile_installer (const DevdProfile *p)
{
  g_autofree char *agents = devd_agents_dir ();
  GPtrArray *argv;

  if (!p->installer)
    return NULL;
  argv = g_ptr_array_new ();
  for (guint i = 0; p->installer[i]; i++) {
    g_autoptr (GString) s = g_string_new (p->installer[i]);

    g_string_replace (s, "{agents}", agents, 0);
    g_ptr_array_add (argv, g_string_free (g_steal_pointer (&s), FALSE));
  }
  g_ptr_array_add (argv, NULL);
  return (char **) g_ptr_array_free (argv, FALSE);
}

char **
devd_profile_sign_in (const DevdProfile *p)
{
  GPtrArray *argv;

  if (!p->sign_in_arguments)
    return NULL;
  argv = g_ptr_array_new ();
  g_ptr_array_add (argv, g_build_filename (g_get_home_dir (), p->program, NULL));
  for (guint i = 0; p->sign_in_arguments[i]; i++)
    g_ptr_array_add (argv, g_strdup (p->sign_in_arguments[i]));
  g_ptr_array_add (argv, NULL);
  return (char **) g_ptr_array_free (argv, FALSE);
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
devd_profile_command (const DevdProfile *p, const char *prompt, const char *mcp_server, gboolean continue_)
{
  char **args = continue_ ? p->continue_arguments : p->arguments;
  GPtrArray *argv;

  if (!args)
    return NULL;
  argv = g_ptr_array_new ();
  g_ptr_array_add (argv, g_build_filename (g_get_home_dir (), p->program, NULL));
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
