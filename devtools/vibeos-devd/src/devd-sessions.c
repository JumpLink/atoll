/* Coding-agent sessions (devd-sessions.h) */
#include "devd-sessions.h"

#include "devd-caps.h"
#include "devd-db.h"
#include "devd-jobs.h"
#include "devd-paths.h"
#include "devd-profiles.h"
#include "devd-project.h"
#include "devd-sandbox.h"

#include <errno.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SCHEMA             "vibeos.Dictate"
#define KEY                "dev-mode"
#define DEFAULT_TIMEOUT_S  3600       /* an hour */
#define MAX_PROMPT         16384
#define OUTPUT_MS          250        /* SessionOutput at most four times a second */
#define LIST_LIMIT         50
#define KEEP_ENDED         64         /* ended sessions whose callers are still known (and refused) */
#define MAX_CALLERS        4096

/* ---- the texts (A13e): what Vibe and App Studio show, as they are ---- */

/* what turning Vibe Dev mode on means: shown before it is turned on the first time, and under the switch */
static const char DISCLOSURE[] =
  "Vibe Dev mode lets Vibe make and change apps for you with a coding agent: a program such as Claude Code, Codex or "
  "OpenCode that you install and sign in to yourself. While it works, the agent sends what you ask, and the files of "
  "the project it works on, to the company behind it (Anthropic, OpenAI, DeepSeek or Z.ai: each agent names its "
  "own), under your own account there. VibeOS does not see, keep or pass on your sign-in. The agent works in the "
  "project's folder and its own settings only, with the internet but without your other files; building and trying "
  "an app run its code in a sandbox, and an app is installed only when you confirm it.";

/* what turning it off does */
static const char SWITCH_OFF[] =
  "Turning Vibe Dev mode off stops every coding agent at once, and Vibe no longer offers to make or change apps. Your "
  "projects, their builds and packages, and the apps you installed stay as they are; so do the agents and their "
  "sign-ins, which you remove in the agents themselves.";

/* ---- state ---- */

typedef struct {
  guint    id;
  char    *project;
  pid_t    group;      /* its process group, which its bus filter is in; 0 until it has one */
  gboolean ended;
  guint64  size;       /* its output's size, as last told */
} Session;

static struct {
  const DevdSessionEvents *events;
  gpointer data;
  GSettings *settings;      /* NULL: there is no key, Vibe Dev mode is off */
  gboolean enabled;
  GHashTable *sessions;     /* id → Session: the running ones and the last ended ones */
  GQueue ended;             /* ids of the ended ones, the oldest first */
  GHashTable *callers;      /* a caller's unique name → its session (0: none) */
  guint output_id;
} S;

static const GDBusErrorEntry error_entries[] = {
  { DEVD_SESSION_ERROR_DEV_MODE_OFF, "vibeos.Devd1.Error.DevModeOff" },
  { DEVD_SESSION_ERROR_NOT_INSTALLED, "vibeos.Devd1.Error.NotInstalled" },
  { DEVD_SESSION_ERROR_BUSY, "vibeos.Devd1.Error.Busy" },
};

GQuark
devd_session_error_quark (void)
{
  static gsize quark = 0;

  g_dbus_error_register_error_domain ("devd-session-error-quark", &quark, error_entries, G_N_ELEMENTS (error_entries));
  return (GQuark) quark;
}

static void
session_free (Session *s)
{
  g_free (s->project);
  g_free (s);
}

static guint
running (void)
{
  GHashTableIter it;
  Session *s;
  guint n = 0;

  if (!S.sessions)
    return 0;
  g_hash_table_iter_init (&it, S.sessions);
  while (g_hash_table_iter_next (&it, NULL, (gpointer *) &s))
    n += !s->ended;
  return n;
}

static void
stop_all (const char *by)
{
  g_autoptr (GList) all = S.sessions ? g_hash_table_get_values (S.sessions) : NULL;

  for (GList *l = all; l; l = l->next) {
    Session *s = l->data;

    if (!s->ended)
      devd_jobs_stop (s->id, by, NULL);
  }
}

/* ---- Vibe Dev mode ---- */

static gboolean
dev_mode (void)
{
  return S.settings && g_settings_get_boolean (S.settings, KEY);
}

/* the key's value now: told when it changed, and every session stopped when it went off */
static void
check_dev_mode (void)
{
  gboolean enabled = dev_mode ();

  if (enabled == S.enabled)
    return;
  S.enabled = enabled;
  devd_db_audit (enabled ? "dev-mode-on" : "dev-mode-off", NULL, NULL);
  if (!enabled)
    stop_all ("dev-mode");
  if (S.events && S.events->dev_mode_changed)
    S.events->dev_mode_changed (enabled, S.data);
}

static void
on_changed (GSettings *settings, const char *key, gpointer data)
{
  check_dev_mode ();
}

void
devd_sessions_init (const DevdSessionEvents *events, gpointer data)
{
  GSettingsSchemaSource *source = g_settings_schema_source_get_default ();
  g_autoptr (GSettingsSchema) schema = source ? g_settings_schema_source_lookup (source, SCHEMA, TRUE) : NULL;
  g_autoptr (GSettingsSchemaKey) key = NULL;

  S.events = events;
  S.data = data;
  S.sessions = g_hash_table_new_full (NULL, NULL, NULL, (GDestroyNotify) session_free);
  S.callers = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  g_queue_init (&S.ended);
  if (!schema || !g_settings_schema_has_key (schema, KEY))
    return;
  key = g_settings_schema_get_key (schema, KEY);
  if (!g_variant_type_equal (g_settings_schema_key_get_value_type (key), G_VARIANT_TYPE_BOOLEAN))
    return;
  S.settings = g_settings_new_full (schema, NULL, NULL);
  g_signal_connect (S.settings, "changed::" KEY, G_CALLBACK (on_changed), NULL);
  /* read once: some backends tell of changes only to a key that has been read */
  S.enabled = g_settings_get_boolean (S.settings, KEY);
}

void
devd_sessions_shutdown (void)
{
  if (S.output_id)
    g_source_remove (S.output_id);
  S.output_id = 0;
  g_clear_object (&S.settings);
  g_clear_pointer (&S.sessions, g_hash_table_unref);
  g_clear_pointer (&S.callers, g_hash_table_unref);
  g_queue_clear (&S.ended);
}

/* ---- the output, and the key again, while sessions run ---- */

static gboolean
on_output (gpointer data)
{
  GHashTableIter it;
  Session *s;

  /* the change signal is how the key is watched; this is in case a backend missed one */
  check_dev_mode ();
  if (!S.sessions || !running ()) {
    S.output_id = 0;
    return G_SOURCE_REMOVE;
  }
  g_hash_table_iter_init (&it, S.sessions);
  while (g_hash_table_iter_next (&it, NULL, (gpointer *) &s)) {
    guint64 size;

    if (s->ended)
      continue;
    size = devd_jobs_log_size (s->id);
    if (size != s->size) {
      s->size = size;
      if (S.events && S.events->session_output)
        S.events->session_output (s->id, size, S.data);
    }
  }
  return G_SOURCE_CONTINUE;
}

/* ---- the texts and the profiles ---- */

static void
add (GVariantBuilder *b, const char *key, GVariant *value)
{
  g_variant_builder_add (b, "{sv}", key, value);
}

GVariant *
devd_sessions_dev_mode (void)
{
  GVariantBuilder b;

  check_dev_mode ();
  g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
  add (&b, "enabled", g_variant_new_boolean (S.enabled));
  add (&b, "available", g_variant_new_boolean (S.settings != NULL));
  add (&b, "running", g_variant_new_uint32 (running ()));
  add (&b, "disclosure", g_variant_new_string (DISCLOSURE));
  add (&b, "switch-off", g_variant_new_string (SWITCH_OFF));
  return g_variant_builder_end (&b);
}

static GVariant *
profile_info (const DevdProfile *p)
{
  g_autofree char *program = devd_profile_find (p);
  GVariantBuilder b;

  g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
  add (&b, "id", g_variant_new_string (p->id));
  add (&b, "name", g_variant_new_string (p->name));
  add (&b, "agent", g_variant_new_string (p->agent));
  add (&b, "provider", g_variant_new_string (p->provider));
  add (&b, "model", g_variant_new_string (p->model));
  add (&b, "disclosure", g_variant_new_string (p->disclosure));
  add (&b, "installed", g_variant_new_boolean (program != NULL));
  add (&b, "program", g_variant_new_string (program ? program : ""));
  add (&b, "install", g_variant_new_string (p->install));
  add (&b, "sign-in", g_variant_new_string (p->sign_in));
  add (&b, "writable", g_variant_new_strv ((const char *const *) p->config_dirs, -1));
  add (&b, "can-continue", g_variant_new_boolean (p->continue_arguments != NULL));
  return g_variant_builder_end (&b);
}

GVariant *
devd_sessions_profiles (void)
{
  g_autoptr (GPtrArray) all = devd_profiles_load ();
  GVariantBuilder b;

  g_variant_builder_init (&b, G_VARIANT_TYPE ("aa{sv}"));
  for (guint i = 0; i < all->len; i++)
    g_variant_builder_add_value (&b, profile_info (all->pdata[i]));
  return g_variant_builder_end (&b);
}

/* ---- starting one ---- */

static int
session_timeout (void)
{
  const char *t = g_getenv ("VIBEOS_DEVD_SESSION_TIMEOUT");
  int s = t ? atoi (t) : 0;

  return s > 0 ? s : DEFAULT_TIMEOUT_S;
}

/* vibeos-dev-mcp, where the agent's client starts it: a program, at a path that goes into JSON and TOML as it is */
static char *
mcp_server (GError **error)
{
  g_autofree char *path = devd_dev_mcp_path ();
  struct stat st;

  for (const char *c = path; *c; c++)
    if (!(g_ascii_isalnum (*c) || strchr ("/._+-", *c)))
      goto bad;
  if (path[0] != '/' || stat (path, &st) != 0 || !S_ISREG (st.st_mode) || access (path, X_OK) != 0)
    goto bad;
  return g_steal_pointer (&path);
bad:
  g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
               "vibeos-dev-mcp, the tools a coding agent builds apps with, is not installed (%s): install the "
               "vibeos-sdk package", path);
  return NULL;
}

/* the profile's own directories: made (0700) when they are not there; a link or a file is not one */
static gboolean
config_dirs (const DevdProfile *p, GError **error)
{
  for (guint i = 0; p->config_dirs[i]; i++) {
    const char *dir = p->config_dirs[i];
    GStatBuf st;

    if (g_lstat (dir, &st) != 0 && errno == ENOENT && g_mkdir_with_parents (dir, 0700) != 0) {
      g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "cannot make %s: %s", dir, g_strerror (errno));
      return FALSE;
    }
    if (g_lstat (dir, &st) != 0 || !S_ISDIR (st.st_mode)) {
      g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                   "%s, %s's own directory, is not a directory (a link is not bound into a session)", dir, p->name);
      return FALSE;
    }
  }
  return TRUE;
}

static gboolean
system_path (const char *path)
{
  return g_str_has_prefix (path, "/usr/") || g_str_has_prefix (path, "/opt/");
}

guint
devd_sessions_start (const char *project, const char *profile, const char *prompt, GVariant *options, GError **error)
{
  /* devd's tools, by interface and on devd's object only: never Sessions */
  static const char *const calls[] = {
    "vibeos.Devd=vibeos.Devd1.Projects.*@/vibeos/Devd", "vibeos.Devd=vibeos.Devd1.Builds.*@/vibeos/Devd",
    "vibeos.Devd=vibeos.Devd1.Runtime.*@/vibeos/Devd", "vibeos.Devd=vibeos.Devd1.Packages.*@/vibeos/Devd",
    "vibeos.Devd=vibeos.Devd1.Sdk.*@/vibeos/Devd", NULL,
  };
  g_autoptr (DevdProfile) p = NULL;
  g_autoptr (GPtrArray) ro = NULL;
  g_autoptr (GPtrArray) rw = NULL;
  g_autofree char *dir = NULL;
  g_autofree char *program = NULL;
  g_autofree char *mcp = NULL;
  g_autofree char *text = NULL;
  g_auto (GStrv) command = NULL;
  g_auto (GStrv) env = NULL;
  g_auto (GStrv) wrapped = NULL;
  gboolean continue_ = FALSE;
  Session *s;
  guint id;

  check_dev_mode ();
  if (!S.enabled) {
    g_set_error_literal (error, DEVD_SESSION_ERROR, DEVD_SESSION_ERROR_DEV_MODE_OFF,
                         S.settings ? "Vibe Dev mode is off: turn it on in Vibe's settings to let a coding agent work "
                                      "on a project"
                                    : "Vibe Dev mode is not there (Vibe is not installed), so no coding agent starts");
    return 0;
  }
  if (options)
    g_variant_lookup (options, "continue", "b", &continue_);
  if (!*prompt || strlen (prompt) > MAX_PROMPT) {
    g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS, "a prompt is 1 to %d bytes of text", MAX_PROMPT);
    return 0;
  }
  if (!(dir = devd_project_path (project, error)) || !(p = devd_profile_get (profile, error)))
    return 0;
  if (running ()) {
    g_autoptr (GList) all = g_hash_table_get_values (S.sessions);

    for (GList *l = all; l; l = l->next)
      if (!((Session *) l->data)->ended) {
        g_set_error (error, DEVD_SESSION_ERROR, DEVD_SESSION_ERROR_BUSY,
                     "a coding agent is working already (session %u, on %s): stop it, or wait for it to finish",
                     ((Session *) l->data)->id, ((Session *) l->data)->project);
        return 0;
      }
  }
  if (continue_ && !p->continue_arguments) {
    g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS, "%s cannot go on with a conversation", p->name);
    return 0;
  }
  if (!devd_caps_check (error))
    return 0;
  if (!(program = devd_profile_find (p))) {
    g_set_error (error, DEVD_SESSION_ERROR, DEVD_SESSION_ERROR_NOT_INSTALLED, "%s is not installed. %s", p->name,
                 p->install);
    return 0;
  }
  if (!(mcp = mcp_server (error)) || !config_dirs (p, error))
    return 0;

  ro = devd_profile_program_binds (p, program);
  if (!system_path (mcp))
    g_ptr_array_add (ro, g_strdup (mcp));
  g_ptr_array_add (ro, NULL);
  rw = g_ptr_array_new_with_free_func (g_free);
  g_ptr_array_add (rw, g_strdup (dir));
  for (guint i = 0; p->config_dirs[i]; i++)
    g_ptr_array_add (rw, g_strdup (p->config_dirs[i]));
  g_ptr_array_add (rw, NULL);
  {
    g_auto (GStrv) own = devd_profile_environment (p, mcp);
    GStrvBuilder *b = g_strv_builder_new ();

    g_strv_builder_add (b, "NO_COLOR=1");
    g_strv_builder_addv (b, (const char **) own);
    env = g_strv_builder_end (b);
    g_strv_builder_unref (b);
  }
  /* a prompt is an argument of its own; one that starts with "-" would be taken for an option */
  text = prompt[0] == '-' ? g_strconcat (" ", prompt, NULL) : g_strdup (prompt);
  command = devd_profile_command (p, program, text, mcp, continue_);
  wrapped = devd_sandbox_wrap_session (command, (const char *const *) ro->pdata, (const char *const *) rw->pdata, dir,
                                       (const char *const *) env, calls, error);
  if (!wrapped)
    return 0;
  if (!(id = devd_jobs_session (project, wrapped, dir, session_timeout (), error)))
    return 0;
  devd_db_session_add (id, p->id, p->name, p->provider);
  devd_db_audit ("session", project, p->id);

  s = g_new0 (Session, 1);
  s->id = id;
  s->project = g_strdup (project);
  g_hash_table_insert (S.sessions, GUINT_TO_POINTER (id), s);
  if (S.events && S.events->session_changed)
    S.events->session_changed (id, "running", "", S.data);
  if (!S.output_id)
    S.output_id = g_timeout_add (OUTPUT_MS, on_output, NULL);
  devd_jobs_session_begin (id);
  /* (it may have ended already: it could not start) */
  s = g_hash_table_lookup (S.sessions, GUINT_TO_POINTER (id));
  if (s && !s->ended)
    s->group = devd_jobs_process_group (id);
  return id;
}

gboolean
devd_sessions_stop (guint session, GError **error)
{
  g_autoptr (DevdSessionRow) row = devd_db_session_get (session);

  if (!row) {
    g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FILE_NOT_FOUND, "there is no session %u", session);
    return FALSE;
  }
  if (devd_jobs_is_running (session))
    devd_jobs_stop (session, "user", NULL);
  return TRUE;
}

gboolean
devd_sessions_is_session (guint job)
{
  g_autoptr (DevdSessionRow) row = devd_db_session_get (job);

  return row != NULL;
}

/* ---- its end ---- */

static void
forget_ended (void)
{
  while (g_queue_get_length (&S.ended) > KEEP_ENDED) {
    gpointer id = g_queue_pop_head (&S.ended);

    g_hash_table_remove (S.sessions, id);
  }
}

void
devd_sessions_job_completed (guint job, const char *state)
{
  Session *s = S.sessions ? g_hash_table_lookup (S.sessions, GUINT_TO_POINTER (job)) : NULL;
  g_autoptr (DevdSessionRow) row = NULL;
  guint64 size;

  if (!s || s->ended)
    return;
  s->ended = TRUE;
  g_queue_push_tail (&S.ended, GUINT_TO_POINTER (job));
  size = devd_jobs_log_size (job);
  if (size != s->size && S.events && S.events->session_output)
    S.events->session_output (job, size, S.data);
  s->size = size;
  row = devd_db_session_get (job);
  if (S.events && S.events->session_changed)
    S.events->session_changed (job, state, row ? row->stopped_by : "", S.data);
  forget_ended ();
}

/* ---- what is asked of one ---- */

static GVariant *
info (guint id)
{
  g_autoptr (DevdSessionRow) row = devd_db_session_get (id);
  g_autoptr (DevdJobRow) job = row ? devd_db_job_get (id) : NULL;
  GVariantBuilder b;

  if (!job)
    return NULL;
  g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
  add (&b, "id", g_variant_new_uint32 (id));
  add (&b, "project", g_variant_new_string (job->project));
  add (&b, "profile", g_variant_new_string (row->profile));
  add (&b, "name", g_variant_new_string (row->name));
  add (&b, "provider", g_variant_new_string (row->provider));
  /* (queued only for the moment between being made and being started) */
  add (&b, "state", g_variant_new_string (!strcmp (job->state, "queued") ? "running" : job->state));
  add (&b, "stopped-by", g_variant_new_string (row->stopped_by));
  add (&b, "message", g_variant_new_string (row->message));
  add (&b, "exit-status", g_variant_new_int32 (job->exit_status));
  add (&b, "started", g_variant_new_int64 (job->started));
  add (&b, "finished", g_variant_new_int64 (job->finished));
  add (&b, "output-size", g_variant_new_uint64 (devd_jobs_log_size (id)));
  return g_variant_builder_end (&b);
}

GVariant *
devd_sessions_info (guint session, GError **error)
{
  GVariant *v = info (session);

  if (!v)
    g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FILE_NOT_FOUND, "there is no session %u", session);
  return v;
}

GVariant *
devd_sessions_list (const char *project)
{
  g_autoptr (GArray) ids = devd_db_sessions_of (project && *project ? project : NULL, LIST_LIMIT);
  GVariantBuilder b;

  g_variant_builder_init (&b, G_VARIANT_TYPE ("aa{sv}"));
  for (guint i = 0; i < ids->len; i++) {
    GVariant *v = info (g_array_index (ids, guint, i));

    if (v)
      g_variant_builder_add_value (&b, v);
  }
  return g_variant_builder_end (&b);
}

/* ---- who is calling ---- */

static Session *
session_of_group (pid_t group)
{
  GHashTableIter it;
  Session *s;

  if (group <= 1 || !S.sessions)
    return NULL;
  g_hash_table_iter_init (&it, S.sessions);
  while (g_hash_table_iter_next (&it, NULL, (gpointer *) &s))
    if (s->group == group)
      return s;
  return NULL;
}

/* A session's calls come through its bus filter, xdg-dbus-proxy, which vibeos-sandbox started in the session's
 * process group (the job's: devd made it a group of its own); nothing in the sandbox can move it out of that group. */
guint
devd_sessions_caller (GDBusConnection *bus, const char *sender, char **project, gboolean *ended)
{
  gpointer cached;
  Session *s;
  guint id;

  *project = NULL;
  *ended = FALSE;
  if (!sender || !S.callers)
    return G_MAXUINT;
  if (g_hash_table_lookup_extended (S.callers, sender, NULL, &cached)) {
    id = GPOINTER_TO_UINT (cached);
    if (!id)
      return 0;
    s = g_hash_table_lookup (S.sessions, GUINT_TO_POINTER (id));
  } else {
    g_autoptr (GVariant) reply = g_dbus_connection_call_sync (bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                              "org.freedesktop.DBus", "GetConnectionUnixProcessID",
                                                              g_variant_new ("(s)", sender), G_VARIANT_TYPE ("(u)"),
                                                              G_DBUS_CALL_FLAGS_NONE, 5000, NULL, NULL);
    guint32 pid = 0;
    pid_t group;

    if (!reply)
      return G_MAXUINT;
    g_variant_get (reply, "(u)", &pid);
    group = pid > 0 ? getpgid ((pid_t) pid) : -1;
    if (group < 0)
      return G_MAXUINT;
    s = session_of_group (group);
    if (g_hash_table_size (S.callers) >= MAX_CALLERS) {
      /* the ones of no session go; a session's would be found again by its group, which an ended session keeps */
      GHashTableIter it;

      g_hash_table_iter_init (&it, S.callers);
      while (g_hash_table_iter_next (&it, NULL, &cached))
        if (!cached)
          g_hash_table_iter_remove (&it);
    }
    g_hash_table_insert (S.callers, g_strdup (sender), GUINT_TO_POINTER (s ? s->id : 0));
    if (!s)
      return 0;
    id = s->id;
  }
  /* a session that ended long ago is forgotten: still a session's caller, and refused */
  *ended = !s || s->ended;
  *project = s ? g_strdup (s->project) : NULL;
  return id;
}
