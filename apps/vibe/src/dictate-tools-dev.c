/* dictate-tools-dev: Vibe Dev mode's tools (dictate-tools-private.h), through vibeos-devd (vibeos.Devd1 on the session
 * bus, devtools/vibeos-devd/dbus/vibeos.Devd1.xml), which does the work for App Studio, vibe-sdk and the coding
 * agents' MCP server too. Nothing here decides what devd decides: what a project is, whether it can be built or
 * packaged, how its code is sandboxed. Like the other tools, each runs on a thread of its own, synchronously.
 *
 * Reading runs at once: the projects, one project, a job's state and its log (its end, or from an offset, at most
 * LOG_MAX bytes). Creating a project, building, running, packaging and installing one are proposals: a card with what
 * will happen and to which app, as devd describes it (its name and id, the permissions it declares, whether its code
 * runs in the developer sandbox, what is wrong with it), run by its button alone (dictate_action_set_tap_only ()):
 * they run code the user may not have read. Installing hands the package to App Installer through devd, so App
 * Installer shows it once more and asks for the password itself; Vibe never sees that prompt. Asking a coding agent to
 * work on a project (a session, A13c) is a proposal as well: its card shows the agent, the task word for word as it
 * will go, and where the project's files and the task go (the agent's provider, in devd's own sentence); devd starts
 * the session only when Vibe calls it after the tap, and never asks the user itself.
 *
 * What a project says of itself (its manifest's name and summary, its problems, its log) was written by whoever made
 * the project. It is shown as it is, but every character that could hide or reorder the text around it (a control
 * character, a bidi override or isolate, a zero-width space) is shown as U+FFFD, and it is cut to a length. Nothing
 * here submits an app to the market (A13d). */
#include "dictate-access.h"
#include "dictate-tools-private.h"

#include <glib/gi18n.h>
#include <string.h>

#define DEVD_NAME        "vibeos.Devd"
#define DEVD_PATH        "/vibeos/Devd"
#define DEVD_PROJECTS    "vibeos.Devd1.Projects"
#define DEVD_BUILDS      "vibeos.Devd1.Builds"
#define DEVD_RUNTIME     "vibeos.Devd1.Runtime"
#define DEVD_PACKAGES    "vibeos.Devd1.Packages"
#define DEVD_SESSIONS    "vibeos.Devd1.Sessions"
/* below the 10 s a tool is given (dictate-talk.c); devd answers at once, a job runs on after the answer */
#define DEVD_TIMEOUT_MS  8000
#define PROJECTS_MAX     20
#define JOBS_MAX         5
#define PROBLEMS_MAX     5
#define PROBLEMS_SHOWN   2      /* on a card; the rest counted */
#define LOG_DEFAULT      4096
#define LOG_MAX          16384  /* what one dev_job_log gives the model at most */
#define LOG_TAIL         1536   /* of a failed job's log, with its status */
#define APP_NAME_MAX         64     /* the manifest's app.name */
#define TEXT_MAX         200
#define TEMPLATE         "basic-gtk"
#define PROMPT_MAX       2000   /* characters of a coding agent's task: what a card can show whole */
#define AGENTS_MAX       10

/* ---------------- helpers ---------------- */

static JsonNode *
finish (JsonBuilder *b)
{
  json_builder_end_object (b);
  return json_builder_get_root (b);
}

static void
add_string (JsonBuilder *b, const char *name, const char *value)
{
  json_builder_set_member_name (b, name);
  json_builder_add_string_value (b, value);
}

static void
add_int (JsonBuilder *b, const char *name, gint64 value)
{
  json_builder_set_member_name (b, name);
  json_builder_add_int_value (b, value);
}

static void
add_bool (JsonBuilder *b, const char *name, gboolean value)
{
  json_builder_set_member_name (b, name);
  json_builder_add_boolean_value (b, value);
}

/* a project's own text, for the card and the model: valid UTF-8; a control or format character (a bidi embedding,
 * override or isolate, a zero-width space, a soft hyphen) as U+FFFD, except the zero-width joiners some scripts and
 * emoji need; a line break and a tab as a space unless `lines` (a log); at most `max` characters, then "…".
 * *hidden, when given, is set when a character was replaced */
static char *
clean_text (const char *text, glong max, gboolean lines, gboolean *hidden)
{
  g_autofree char *valid = g_utf8_make_valid (text ? text : "", -1);
  GString *out = g_string_new (NULL);
  glong n = 0;

  for (const char *p = valid; *p; p = g_utf8_next_char (p))
    {
      gunichar c = g_utf8_get_char (p);
      GUnicodeType type = g_unichar_type (c);

      if (n == max)
        {
          g_string_append (out, "…");
          break;
        }
      if ((c == '\n' || c == '\t') && lines)
        ;
      else if (c == '\n' || c == '\t' || c == '\r')
        c = ' ';
      else if (type == G_UNICODE_CONTROL || type == G_UNICODE_LINE_SEPARATOR
               || type == G_UNICODE_PARAGRAPH_SEPARATOR
               || (type == G_UNICODE_FORMAT && c != 0x200C && c != 0x200D))
        {
          c = 0xFFFD;
          if (hidden)
            *hidden = TRUE;
        }
      g_string_append_unichar (out, c);
      n++;
    }
  return g_string_free (out, FALSE);
}

static char *
clean (const char *text, glong max)
{
  return clean_text (text, max, FALSE, NULL);
}

/* an app id as vd_app_id_is_valid () (devtools/manifest) has it: two or more dot-separated parts of ASCII letters,
 * digits and underscores, none empty or starting with a digit, each at most 63 characters, at most 120 in all. Never
 * a path */
static gboolean
app_id_ok (const char *id)
{
  guint parts = 0;
  gsize len = 0;

  if (!id || strlen (id) < 3 || strlen (id) > 120)
    return FALSE;
  for (const char *p = id; ; p++)
    {
      if (*p == '.' || !*p)
        {
          if (len == 0 || len > 63 || g_ascii_isdigit (p[-(gssize) len]))
            return FALSE;
          parts++;
          len = 0;
          if (!*p)
            break;
          continue;
        }
      if (!g_ascii_isalnum (*p) && *p != '_')
        return FALSE;
      len++;
    }
  return parts >= 2;
}

/* VibeOS's own namespace: vibeos.* is the system's (devd packages none), top.vibeos.* is for VibeOS and its verified
 * publishers (architecture.md §2) */
static gboolean
vibeos_namespace (const char *id)
{
  return !g_ascii_strncasecmp (id, "vibeos.", 7) || !g_ascii_strncasecmp (id, "top.vibeos.", 11);
}

/* the project the model named: an app id, or NULL with what to tell it */
static const char *
project_arg (JsonObject *args, GError **error)
{
  const char *id = tool_arg_string (args, "project");

  if (!id)
    {
      tool_error (error, "Which project is missing: dev_list_projects gives their ids.");
      return NULL;
    }
  if (!app_id_ok (id))
    {
      g_autofree char *shown = clean (id, 64);

      tool_error (error, "\"%s\" is not a project's app id: use one dev_list_projects gives.", shown);
      return NULL;
    }
  return id;
}

/* ---------------- devd ---------------- */

static gboolean
devd_absent (GError *e)
{
  return g_error_matches (e, G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN)
         || g_error_matches (e, G_DBUS_ERROR, G_DBUS_ERROR_NAME_HAS_NO_OWNER)
         || g_error_matches (e, G_DBUS_ERROR, G_DBUS_ERROR_SPAWN_SERVICE_NOT_FOUND)
         || g_error_matches (e, G_DBUS_ERROR, G_DBUS_ERROR_SPAWN_EXEC_FAILED);
}

/* devd's answer, or NULL with its own sentence (its D-Bus error name taken off). `card`: the sentence is for the card
 * (translated where it is Vibe's), else for the model */
static GVariant *
devd_call (const char *interface, const char *method, GVariant *parameters, const char *reply, gboolean card,
           GCancellable *cancellable, GError **error)
{
  g_autoptr (GDBusConnection) bus = g_bus_get_sync (G_BUS_TYPE_SESSION, cancellable, error);
  g_autoptr (GError) e = NULL;
  GVariant *result;

  if (!bus)
    {
      if (parameters)
        g_variant_unref (g_variant_ref_sink (parameters));
      return NULL;
    }
  result = g_dbus_connection_call_sync (bus, DEVD_NAME, DEVD_PATH, interface, method, parameters,
                                        reply ? G_VARIANT_TYPE (reply) : NULL, G_DBUS_CALL_FLAGS_NONE,
                                        DEVD_TIMEOUT_MS, cancellable, &e);
  if (result)
    return result;
  if (devd_absent (e))
    g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                         card ? _("The developer tools cannot be reached")
                              : "The developer tools (vibeos-devd) cannot be reached: say so.");
  /* a devd from before the coding agents' sessions (A13c) */
  else if (g_error_matches (e, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD)
           || g_error_matches (e, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_INTERFACE))
    g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                         card ? _("The developer tools here cannot do this yet")
                              : "The developer tools here (vibeos-devd) cannot do this yet: say so.");
  else
    {
      g_autofree char *said = NULL;

      g_dbus_error_strip_remote_error (e);
      said = clean (e->message, TEXT_MAX);
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, said);
    }
  return NULL;
}

static GVariant *
devd (ToolRun *run, const char *interface, const char *method, GVariant *parameters, const char *reply,
      GError **error)
{
  return devd_call (interface, method, parameters, reply, FALSE, tool_run_cancellable (run), error);
}

/* the a{sv} of a reply ("(a{sv})") */
static GVariant *
devd_dict (ToolRun *run, const char *interface, const char *method, GVariant *parameters, GError **error)
{
  g_autoptr (GVariant) reply = devd (run, interface, method, parameters, "(a{sv})", error);

  return reply ? g_variant_get_child_value (reply, 0) : NULL;
}

static const char *
dict_string (GVariant *dict, const char *key)
{
  const char *s = NULL;

  return dict && g_variant_lookup (dict, key, "&s", &s) ? s : "";
}

static gboolean
dict_bool (GVariant *dict, const char *key)
{
  gboolean b = FALSE;

  return dict && g_variant_lookup (dict, key, "b", &b) && b;
}

/* (owned array, its strings the dict's) */
static const char **
dict_strv (GVariant *dict, const char *key)
{
  const char **v = NULL;

  if (!dict || !g_variant_lookup (dict, key, "^a&s", &v))
    v = g_new0 (const char *, 1);
  return v;
}

/* ---------------- what the card shows of a project ---------------- */

/* the sandbox's permissions, in its order, as Settings names them (apps/settings/src/ns-perms.c) */
static const struct {
  const char *name;
  const char *title;
} PERMISSIONS[] = {
  { "network", N_("Network") },
  { "location", N_("Location") },
  { "camera", N_("Camera") },
  { "microphone", N_("Microphone") },
  { "contacts", N_("Contacts") },
  { "calendar", N_("Calendar") },
  { "phone", N_("Phone") },
  { "sms", N_("SMS") },
  { "files", N_("Files and media") },
  { "background", N_("Run in the background") },
};

/* "Network, Camera", in the sandbox's order, then what is not one of its permissions, quoted; "None". *all: it asks
 * for every one */
static char *
permissions_text (const char *const *declared, gboolean *all)
{
  g_autoptr (GPtrArray) shown = g_ptr_array_new_with_free_func (g_free);
  guint known = 0;

  for (guint i = 0; i < G_N_ELEMENTS (PERMISSIONS); i++)
    if (g_strv_contains (declared, PERMISSIONS[i].name))
      {
        g_ptr_array_add (shown, g_strdup (_(PERMISSIONS[i].title)));
        known++;
      }
  for (guint i = 0; declared[i]; i++)
    {
      gboolean ours = FALSE;

      for (guint j = 0; j < G_N_ELEMENTS (PERMISSIONS) && !ours; j++)
        ours = !strcmp (declared[i], PERMISSIONS[j].name);
      if (!ours)
        {
          g_autofree char *name = clean (declared[i], 32);
          g_ptr_array_add (shown, g_strdup_printf ("“%s”", name));
        }
    }
  *all = known == G_N_ELEMENTS (PERMISSIONS);
  if (!shown->len)
    return g_strdup (_("None"));
  g_ptr_array_add (shown, NULL);
  return g_strjoinv (", ", (char **) shown->pdata);
}

/* a project as devd's GetProject describes it */
typedef struct {
  char *id;                     /* the directory's: what devd acts on */
  char *name;                   /* cleaned; the id when it has none */
  char *version;
  gboolean hidden;              /* its name had characters shown as U+FFFD */
  gboolean built, valid;
  GVariant *dict;
} Project;

static void
project_free (Project *p)
{
  g_free (p->id);
  g_free (p->name);
  g_free (p->version);
  if (p->dict)
    g_variant_unref (p->dict);
  g_free (p);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (Project, project_free)

static Project *
project_get (ToolRun *run, const char *id, GError **error)
{
  GVariant *dict = devd_dict (run, DEVD_PROJECTS, "GetProject", g_variant_new ("(s)", id), error);
  Project *p;
  const char *name;

  if (!dict)
    return NULL;
  p = g_new0 (Project, 1);
  p->dict = dict;
  p->id = g_strdup (id);
  name = dict_string (dict, "name");
  p->name = *name ? clean_text (name, APP_NAME_MAX, FALSE, &p->hidden) : g_strdup (id);
  p->version = clean (dict_string (dict, "version"), 64);
  p->built = dict_bool (dict, "built");
  p->valid = dict_bool (dict, "valid");
  return p;
}

/* "Name (top.example.notes)", for the model and the action log */
static char *
project_named (Project *p)
{
  return g_strdup_printf ("%s (%s)", p->name, p->id);
}

/* the rows every project card has: the app, its id and version; what is odd about it (its id in VibeOS's own
 * namespace, characters hidden in its name) */
static void
card_project (DictateAction *action, Project *p)
{
  dictate_action_add_field (action, _("App"), p->name);
  dictate_action_add_field (action, _("App id"), p->id);
  if (*p->version)
    dictate_action_add_field (action, _("Version"), p->version);
}

static void
card_notes (DictateAction *action, Project *p, gboolean every_permission)
{
  if (vibeos_namespace (p->id))
    dictate_action_add_field (action, _("Note"), _("Its id is in VibeOS's own namespace"));
  if (p->hidden)
    dictate_action_add_field (action, _("Note"), _("Its name has hidden characters, shown as �"));
  if (every_permission)
    dictate_action_add_field (action, _("Note"), _("It asks for every permission"));
}

/* the first problems, a line each, and how many more */
static char *
problems_text (const char *const *problems)
{
  GString *out = g_string_new (NULL);
  guint n = g_strv_length ((char **) problems);

  for (guint i = 0; i < n && i < PROBLEMS_SHOWN; i++)
    {
      g_autofree char *line = clean (problems[i], 120);
      g_string_append_printf (out, "%s%s", i ? "\n" : "", line);
    }
  if (n > PROBLEMS_SHOWN)
    g_string_append_printf (out, "\n+%u", n - PROBLEMS_SHOWN);
  return g_string_free (out, FALSE);
}

static void
card_problems (DictateAction *action, Project *p)
{
  g_autofree const char **problems = dict_strv (p->dict, "problems");

  if (problems[0])
    {
      g_autofree char *text = problems_text (problems);
      dictate_action_add_field (action, _("Problems"), text);
    }
}

/* how its code runs here (devd's "sandbox": "on", "off" or "missing"); `run`: a preview, with its permissions */
static const char *
sandbox_text (const char *state, gboolean preview)
{
  if (!g_strcmp0 (state, "on"))
    return preview ? _("On: it gets only the permissions above")
                   : _("On: it sees only its own project, and compiles offline");
  if (!g_strcmp0 (state, "off"))
    return _("Off: it runs with all your rights");
  return _("Missing: the developer tools will refuse it");
}

/* for the model: the problems, at most PROBLEMS_MAX, and what is odd */
static void
add_problems (JsonBuilder *b, const char *const *problems)
{
  json_builder_set_member_name (b, "problems");
  json_builder_begin_array (b);
  for (guint i = 0; problems[i] && i < PROBLEMS_MAX; i++)
    {
      g_autofree char *line = clean (problems[i], TEXT_MAX);
      json_builder_add_string_value (b, line);
    }
  json_builder_end_array (b);
}

static void
add_strings (JsonBuilder *b, const char *name, const char *const *list, guint max)
{
  json_builder_set_member_name (b, name);
  json_builder_begin_array (b);
  for (guint i = 0; list[i] && i < max; i++)
    {
      g_autofree char *s = clean (list[i], 32);
      json_builder_add_string_value (b, s);
    }
  json_builder_end_array (b);
}

static void
add_notes (JsonBuilder *b, Project *p, gboolean every_permission)
{
  json_builder_set_member_name (b, "notes");
  json_builder_begin_array (b);
  if (vibeos_namespace (p->id))
    json_builder_add_string_value (b, "Its id is in VibeOS's own namespace (vibeos.* or top.vibeos.*).");
  if (p->hidden)
    json_builder_add_string_value (b, "Its name has hidden characters (controls or bidi overrides), shown as "
                                      "U+FFFD.");
  if (every_permission)
    json_builder_add_string_value (b, "It asks for every permission.");
  json_builder_end_array (b);
}

/* what the model is told of a card: what it shows, and that nothing happens before the tap */
static void
card_status (JsonBuilder *b, const char *what, const char *button, const char *then)
{
  g_autofree char *shown = g_strdup_printf ("A card on the screen with %s and a %s button.", what, button);
  g_autofree char *status = g_strdup_printf ("Not done yet: only when the user taps %s (saying it does not do it). "
                                             "Say in one short sentence what it will do, and to tap %s.%s%s",
                                             button, button, then ? " " : "", then ? then : "");

  add_string (b, "shown", shown);
  add_string (b, "status", status);
}

/* ---------------- what a card does, on its tap ---------------- */

/* the card's sentence for what devd said */
static gboolean
devd_do (const char *interface, const char *method, GVariant *parameters, const char *reply, GError **error)
{
  g_autoptr (GVariant) result = devd_call (interface, method, parameters, reply, TRUE, NULL, error);

  return result != NULL;
}

/* `text`: the template, a line break, the name */
static gboolean
do_create (const char *id, const char *text, GError **error)
{
  g_auto (GStrv) parts = g_strsplit (text, "\n", 2);

  return devd_do (DEVD_PROJECTS, "CreateProject", g_variant_new ("(sss)", parts[0], id, parts[1] ? parts[1] : id),
                  "(s)", error);
}

static gboolean
do_build (const char *id, const char *unused, GError **error)
{
  return devd_do (DEVD_BUILDS, "StartBuild", g_variant_new ("(s)", id), "(u)", error);
}

static gboolean
do_run (const char *id, const char *unused, GError **error)
{
  return devd_do (DEVD_RUNTIME, "Launch", g_variant_new ("(s)", id), "(u)", error);
}

static gboolean
do_package (const char *id, const char *unused, GError **error)
{
  return devd_do (DEVD_PACKAGES, "CreatePackage", g_variant_new ("(s)", id), "(u)", error);
}

/* App Installer's own flow: devd checks the package once more and hands it to vibeos.Installer1.InstallFile, which
 * shows it and asks for the password (polkit); devd follows it as an "install" job */
static gboolean
do_install (const char *id, const char *unused, GError **error)
{
  return devd_do (DEVD_PACKAGES, "InstallPackage", g_variant_new ("(s)", id), "(u)", error);
}

/* ---------------- the coding agents ---------------- */

/* devd's profiles (aa{sv}), or NULL with what to tell the model */
static GVariant *
profiles_get (ToolRun *run, GError **error)
{
  g_autoptr (GVariant) reply = devd (run, DEVD_SESSIONS, "ListProfiles", NULL, "(aa{sv})", error);

  return reply ? g_variant_get_child_value (reply, 0) : NULL;
}

/* the profile `id`, or NULL */
static GVariant *
profile_find (GVariant *profiles, const char *id)
{
  for (gsize i = 0; i < g_variant_n_children (profiles); i++)
    {
      GVariant *profile = g_variant_get_child_value (profiles, i);

      if (!g_strcmp0 (dict_string (profile, "id"), id))
        return profile;
      g_variant_unref (profile);
    }
  return NULL;
}

/* "Claude Code (claude-code), Codex (codex)": the installed ones, or every one */
static char *
profiles_named (GVariant *profiles, gboolean installed_only)
{
  g_autoptr (GPtrArray) names = g_ptr_array_new_with_free_func (g_free);

  for (gsize i = 0; i < g_variant_n_children (profiles) && names->len < AGENTS_MAX; i++)
    {
      g_autoptr (GVariant) profile = g_variant_get_child_value (profiles, i);
      g_autofree char *name = clean (dict_string (profile, "name"), 40);

      if (!installed_only || dict_bool (profile, "installed"))
        g_ptr_array_add (names, g_strdup_printf ("%s (%s)", name, dict_string (profile, "id")));
    }
  g_ptr_array_add (names, NULL);
  return g_strjoinv (", ", (char **) names->pdata);
}

/* the agents, for dev_list_projects: nothing when this devd has none */
static void
add_agents (JsonBuilder *b, ToolRun *run)
{
  g_autoptr (GVariant) profiles = profiles_get (run, NULL);

  if (!profiles)
    return;
  json_builder_set_member_name (b, "agents");
  json_builder_begin_array (b);
  for (gsize i = 0; i < g_variant_n_children (profiles) && i < AGENTS_MAX; i++)
    {
      g_autoptr (GVariant) profile = g_variant_get_child_value (profiles, i);
      g_autofree char *name = clean (dict_string (profile, "name"), 40);
      g_autofree char *provider = clean (dict_string (profile, "provider"), 40);

      json_builder_begin_object (b);
      add_string (b, "agent", dict_string (profile, "id"));
      add_string (b, "name", name);
      add_string (b, "provider", provider);
      add_bool (b, "installed", dict_bool (profile, "installed"));
      json_builder_end_object (b);
    }
  json_builder_end_array (b);
}

/* ---------------- reading ---------------- */

JsonNode *
tool_dev_list_projects (JsonObject *args, ToolRun *run, GError **error)
{
  g_autoptr (GVariant) projects = devd (run, DEVD_PROJECTS, "ListProjects", NULL, "(a(ssss))", error);
  g_autoptr (GVariant) templates = projects ? devd (run, DEVD_PROJECTS, "ListTemplates", NULL, "(as)", error) : NULL;
  g_autoptr (JsonBuilder) b = json_builder_new ();
  g_autofree const char **names = NULL;
  GVariantIter *it;
  const char *id, *name, *version, *path;
  guint n = 0;

  if (!templates)
    return NULL;
  json_builder_begin_object (b);
  json_builder_set_member_name (b, "projects");
  json_builder_begin_array (b);
  g_variant_get (projects, "(a(ssss))", &it);
  /* (never the directory: the model needs the id, and the path names the user) */
  while (g_variant_iter_next (it, "(&s&s&s&s)", &id, &name, &version, &path))
    if (n++ < PROJECTS_MAX)
      {
        g_autofree char *shown_id = clean (id, 120);
        g_autofree char *shown_name = clean (*name ? name : id, APP_NAME_MAX);
        g_autofree char *shown_version = clean (version, 64);

        json_builder_begin_object (b);
        add_string (b, "project", shown_id);
        add_string (b, "name", shown_name);
        add_string (b, "version", shown_version);
        json_builder_end_object (b);
      }
  g_variant_iter_free (it);
  json_builder_end_array (b);
  add_int (b, "count", n);
  g_variant_get (templates, "(^a&s)", &names);
  add_strings (b, "templates", names, 20);
  add_agents (b, run);
  if (!n)
    add_string (b, "note", "There are no app projects yet: dev_propose_create prepares one.");
  return finish (b);
}

/* the project's jobs, the newest first (devd's ListJobs: id, kind, state, exit status) */
static GVariant *
jobs_of (ToolRun *run, const char *id, GError **error)
{
  g_autoptr (GVariant) reply = devd (run, DEVD_BUILDS, "ListJobs", g_variant_new ("(s)", id), "(a(ussi))", error);

  return reply ? g_variant_get_child_value (reply, 0) : NULL;
}

JsonNode *
tool_dev_project_info (JsonObject *args, ToolRun *run, GError **error)
{
  const char *id = project_arg (args, error);
  g_autoptr (Project) p = id ? project_get (run, id, error) : NULL;
  g_autoptr (GVariant) jobs = NULL, package = NULL;
  g_autoptr (JsonBuilder) b = json_builder_new ();
  g_autofree const char **permissions = NULL, **problems = NULL;
  g_autofree char *summary = NULL;
  gboolean all = FALSE;

  if (!p)
    return NULL;
  permissions = dict_strv (p->dict, "permissions");
  problems = dict_strv (p->dict, "problems");
  summary = clean (dict_string (p->dict, "summary"), 120);
  g_free (permissions_text (permissions, &all));
  json_builder_begin_object (b);
  add_string (b, "project", p->id);
  add_string (b, "name", p->name);
  add_string (b, "version", p->version);
  add_string (b, "summary", summary);
  add_bool (b, "built", p->built);
  add_bool (b, "valid", p->valid);
  add_problems (b, problems);
  add_strings (b, "permissions", permissions, 16);
  add_string (b, "sandbox", dict_string (p->dict, "sandbox"));
  add_string (b, "resource_limits", dict_string (p->dict, "caps"));
  add_notes (b, p, all);
  if ((jobs = jobs_of (run, id, NULL)))
    {
      GVariantIter it;
      const char *kind, *state;
      guint job, n = 0;
      gint exit_status;

      json_builder_set_member_name (b, "jobs");
      json_builder_begin_array (b);
      g_variant_iter_init (&it, jobs);
      while (n++ < JOBS_MAX && g_variant_iter_next (&it, "(u&s&si)", &job, &kind, &state, &exit_status))
        {
          json_builder_begin_object (b);
          add_int (b, "job", job);
          add_string (b, "kind", kind);
          add_string (b, "state", state);
          json_builder_end_object (b);
        }
      json_builder_end_array (b);
    }
  /* its package, once one was made */
  if ((package = devd_dict (run, DEVD_PACKAGES, "GetPackage", g_variant_new ("(s)", id), NULL))
      && *dict_string (package, "file"))
    {
      g_autofree const char **package_problems = dict_strv (package, "problems");
      g_autofree char *version = clean (dict_string (package, "version"), 64);

      json_builder_set_member_name (b, "package");
      json_builder_begin_object (b);
      add_string (b, "name", dict_string (package, "package"));
      add_string (b, "version", version);
      add_bool (b, "can_be_installed", dict_bool (package, "valid"));
      add_problems (b, package_problems);
      json_builder_end_object (b);
    }
  return finish (b);
}

static gboolean
job_finished (const char *state)
{
  return !g_strcmp0 (state, "succeeded") || !g_strcmp0 (state, "failed") || !g_strcmp0 (state, "cancelled");
}

/* the job the model means: `job` when it gave one (it must be the project's), else the project's newest (of `kind`
 * when it gave one); 0 with *none when it has none */
static guint
which_job (JsonObject *args, ToolRun *run, const char *id, gboolean *none, GError **error)
{
  gint64 job = tool_arg_int (args, "job", 0);
  const char *kind = tool_arg_string (args, "kind");
  g_autoptr (GVariant) jobs = jobs_of (run, id, error);
  GVariantIter it;
  const char *k, *state;
  guint j;
  gint exit_status;

  *none = FALSE;
  if (!jobs)
    return 0;
  g_variant_iter_init (&it, jobs);
  while (g_variant_iter_next (&it, "(u&s&si)", &j, &k, &state, &exit_status))
    if (job > 0 ? j == job : !kind || !strcmp (k, kind))
      return j;
  if (job > 0)
    {
      tool_error (error, "There is no job %" G_GINT64_FORMAT " of %s: dev_project_info lists its jobs.", job, id);
      return 0;
    }
  *none = TRUE;
  return 0;
}

/* up to `max` bytes of the job's log from *offset, as text (clean_text's, its lines kept) cut on a character's
 * boundary at its end, and with `align` at its start too (*offset then moves past what was skipped); *next is where
 * the next read starts */
static char *
read_output (ToolRun *run, const char *interface, const char *method, guint job, guint64 *offset, gboolean align,
             gsize max, guint64 *next, GError **error)
{
  g_autoptr (GByteArray) data = g_byte_array_new ();
  guint64 at = *offset;
  gsize keep, skip = 0;

  while (data->len < max)
    {
      g_autoptr (GVariant) reply = devd (run, interface, method, g_variant_new ("(ut)", job, at), "(ayt)", error);
      g_autoptr (GVariant) bytes = NULL;
      const guint8 *p;
      gsize n;
      guint64 after;

      if (!reply)
        return NULL;
      g_variant_get (reply, "(@ayt)", &bytes, &after);
      p = g_variant_get_fixed_array (bytes, &n, 1);
      if (n == 0 || after <= at)
        break;
      g_byte_array_append (data, p, MIN (n, max - data->len));
      at = after;
    }
  keep = data->len;
  /* a character the read cut in two is left for the next */
  if (keep > 0)
    {
      gsize start = keep;

      while (start > 0 && keep - start < 4 && (data->data[start - 1] & 0xC0) == 0x80)
        start--;
      if (start > 0)
        {
          guint8 lead = data->data[start - 1];
          gsize need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;

          if (lead >= 0xC0 && keep - (start - 1) < need)
            keep = start - 1;
        }
    }
  while (align && skip < keep && skip < 3 && (data->data[skip] & 0xC0) == 0x80)
    skip++;
  *next = *offset + keep;
  *offset += skip;
  {
    g_autofree char *text = g_strndup ((const char *) data->data + skip, keep - skip);
    return clean_text (text, G_MAXLONG, TRUE, NULL);
  }
}

/* a job's log (a session's too: it is a job) */
static char *
read_log (ToolRun *run, guint job, guint64 *offset, gboolean align, gsize max, guint64 *next, GError **error)
{
  return read_output (run, DEVD_BUILDS, "GetJobLog", job, offset, align, max, next, error);
}

static void
add_when (JsonBuilder *b, const char *name, gint64 seconds)
{
  if (seconds > 0)
    {
      g_autofree char *when = tool_when (seconds * 1000, TRUE);
      add_string (b, name, when);
    }
}

JsonNode *
tool_dev_job_status (JsonObject *args, ToolRun *run, GError **error)
{
  const char *id = project_arg (args, error);
  g_autoptr (JsonBuilder) b = json_builder_new ();
  g_autoptr (GVariant) dict = NULL;
  gboolean none = FALSE;
  guint job = id ? which_job (args, run, id, &none, error) : 0;
  const char *state, *kind;
  gint32 exit_status = -1;
  gint64 started = 0, finished = 0;
  guint64 size = 0;

  if (!job && !none)
    return NULL;
  if (job && !(dict = devd_dict (run, DEVD_BUILDS, "GetJob", g_variant_new ("(u)", job), error)))
    return NULL;
  json_builder_begin_object (b);
  add_string (b, "project", id);
  if (none)
    {
      add_string (b, "jobs", "none");
      add_string (b, "note", "It has not been built, run, packaged or installed yet.");
      return finish (b);
    }
  state = dict_string (dict, "state");
  kind = dict_string (dict, "kind");
  g_variant_lookup (dict, "exit-status", "i", &exit_status);
  g_variant_lookup (dict, "started", "x", &started);
  g_variant_lookup (dict, "finished", "x", &finished);
  g_variant_lookup (dict, "log-size", "t", &size);
  add_int (b, "job", job);
  add_string (b, "kind", kind);
  add_string (b, "state", state);
  add_bool (b, "done", job_finished (state));
  if (job_finished (state))
    add_int (b, "exit_status", exit_status);
  add_when (b, "started", started);
  add_when (b, "finished", finished);
  add_int (b, "log_size", (gint64) size);
  /* why it failed is at the end of its log */
  if (!strcmp (state, "failed"))
    {
      guint64 from = size > LOG_TAIL ? size - LOG_TAIL : 0, next = 0;
      g_autofree char *tail = read_log (run, job, &from, TRUE, LOG_TAIL, &next, NULL);

      if (tail)
        add_string (b, "log_tail", tail);
    }
  return finish (b);
}

JsonNode *
tool_dev_job_log (JsonObject *args, ToolRun *run, GError **error)
{
  const char *id = project_arg (args, error);
  g_autoptr (JsonBuilder) b = json_builder_new ();
  g_autoptr (GVariant) dict = NULL;
  gboolean none = FALSE;
  guint job = id ? which_job (args, run, id, &none, error) : 0;
  gsize max = (gsize) CLAMP (tool_arg_int (args, "max_bytes", LOG_DEFAULT), 1, LOG_MAX);
  gint64 from = tool_arg_int (args, "offset", -1);
  gboolean tail = from < 0;
  guint64 size = 0, offset, next = 0;
  g_autofree char *text = NULL;
  const char *state;

  if (!job)
    {
      if (none)
        tool_error (error, "%s has no jobs yet, so no log.", id);
      return NULL;
    }
  if (!(dict = devd_dict (run, DEVD_BUILDS, "GetJob", g_variant_new ("(u)", job), error)))
    return NULL;
  g_variant_lookup (dict, "log-size", "t", &size);
  state = dict_string (dict, "state");
  offset = tail ? (size > max ? size - max : 0) : (guint64) from;
  /* the end of the log starts on a character */
  if (!(text = read_log (run, job, &offset, tail, max, &next, error)))
    return NULL;
  if (next > size)
    size = next;
  json_builder_begin_object (b);
  add_string (b, "project", id);
  add_int (b, "job", job);
  add_string (b, "kind", dict_string (dict, "kind"));
  add_string (b, "state", state);
  add_int (b, "offset", (gint64) offset);
  add_int (b, "next_offset", (gint64) next);
  add_int (b, "log_size", (gint64) size);
  add_bool (b, "more", next < size || !job_finished (state));
  add_string (b, "text", text);
  return finish (b);
}

/* ---------------- proposals ---------------- */

/* a project card's start: the project as devd has it, or NULL with what to tell the model; refused before any card
 * when devd would refuse it anyway (no sandbox) */
static Project *
proposal_project (JsonObject *args, ToolRun *run, GError **error)
{
  const char *id = project_arg (args, error);
  Project *p = id ? project_get (run, id, error) : NULL;

  if (p && !g_strcmp0 (dict_string (p->dict, "sandbox"), "missing"))
    {
      tool_error (error, "The developer sandbox (vibeos-sandbox) is not installed, so the developer tools refuse to "
                         "build or run anything: say so.");
      project_free (p);
      return NULL;
    }
  return p;
}

/* the card's model-facing rest: the app, its problems and what is odd about it */
static void
add_project (JsonBuilder *b, Project *p, const char *const *permissions, gboolean all)
{
  g_autofree const char **problems = dict_strv (p->dict, "problems");

  add_string (b, "project", p->id);
  add_string (b, "name", p->name);
  add_string (b, "version", p->version);
  add_problems (b, problems);
  if (permissions)
    add_strings (b, "permissions", permissions, 16);
  add_notes (b, p, all);
}

JsonNode *
tool_dev_propose_create (JsonObject *args, ToolRun *run, GError **error)
{
  const char *name = tool_arg_string (args, "name"), *id = tool_arg_string (args, "app_id");
  const char *template = tool_arg_string (args, "template");
  g_autoptr (GVariant) templates = NULL, projects = NULL;
  g_autoptr (JsonBuilder) b = json_builder_new ();
  g_autoptr (DictateAction) action = NULL;
  g_autofree const char **names = NULL;
  g_autofree char *derived = NULL, *text = NULL, *about = NULL, *what = NULL, *shown = NULL;
  gboolean hidden = FALSE;

  if (!name)
    {
      tool_error (error, "The app's name is missing: ask the user what to call it.");
      return NULL;
    }
  /* the manifest's rule for app.name (vd_app_name_is_valid): 1 to 64 characters, nothing that hides or breaks it */
  shown = clean_text (name, APP_NAME_MAX, FALSE, &hidden);
  if (hidden || g_utf8_strlen (name, -1) > APP_NAME_MAX || strcmp (shown, name) || strpbrk (name, "\"\\<>&"))
    {
      tool_error (error, "\"%s\" cannot be an app's name: at most 64 characters, without quotes, backslashes, < > "
                         "or &. Ask the user for another.", shown);
      return NULL;
    }
  if (!id)
    {
      /* top.example. and the name's letters and digits in lower case: top.example.notes */
      GString *last = g_string_new (NULL);

      for (const char *p = name; *p; p++)
        if (g_ascii_isalnum (*p))
          g_string_append_c (last, g_ascii_tolower (*p));
        else if ((*p == ' ' || *p == '-' || *p == '_') && last->len && last->str[last->len - 1] != '_')
          g_string_append_c (last, '_');
      while (last->len && last->str[last->len - 1] == '_')
        g_string_truncate (last, last->len - 1);
      if (!last->len || g_ascii_isdigit (last->str[0]))
        g_string_prepend (last, "app_");
      derived = g_strdup_printf ("top.example.%s", last->str);
      g_string_free (last, TRUE);
      id = derived;
    }
  if (!app_id_ok (id))
    {
      g_autofree char *bad = clean (id, 64);

      tool_error (error, "\"%s\" is not an app id: reverse DNS of letters, digits and underscores, as "
                         "top.example.notes.", bad);
      return NULL;
    }
  if (vibeos_namespace (id))
    {
      tool_error (error, "%s is in VibeOS's own namespace: choose another id, as top.example.notes.", id);
      return NULL;
    }
  if (!template)
    template = TEMPLATE;
  if (!(templates = devd (run, DEVD_PROJECTS, "ListTemplates", NULL, "(as)", error))
      || !(projects = devd (run, DEVD_PROJECTS, "ListProjects", NULL, "(a(ssss))", error)))
    return NULL;
  g_variant_get (templates, "(^a&s)", &names);
  if (!g_strv_contains (names, template))
    {
      g_autofree char *bad = clean (template, 40);

      tool_error (error, "There is no template \"%s\": dev_list_projects lists them.", bad);
      return NULL;
    }
  {
    GVariantIter *it;
    const char *pid, *pname, *pversion, *ppath;
    gboolean taken = FALSE;

    g_variant_get (projects, "(a(ssss))", &it);
    while (!taken && g_variant_iter_next (it, "(&s&s&s&s)", &pid, &pname, &pversion, &ppath))
      taken = !strcmp (pid, id);
    g_variant_iter_free (it);
    if (taken)
      {
        tool_error (error, "There is already a project %s: use it (dev_project_info), or ask the user for another "
                           "name.", id);
        return NULL;
      }
  }
  text = g_strdup_printf ("%s\n%s", template, name);
  about = g_strdup_printf ("the new app project %s (%s), from the %s template", name, id, template);
  action = dictate_action_new ("create an app project", _("New app"), NULL, _("Create"), _("Created"), about,
                               do_create, id, text);
  dictate_action_set_tap_only (action);
  dictate_action_set_log (action, "dev_propose_create", NULL);
  dictate_action_add_field (action, _("New app"), name);
  dictate_action_add_field (action, _("App id"), id);
  dictate_action_add_field (action, _("Template"), template);
  tool_run_propose (run, action);
  what = g_strdup_printf ("the new app project %s (%s), from the %s template", name, id, template);
  json_builder_begin_object (b);
  add_string (b, "project", id);
  add_string (b, "name", name);
  add_string (b, "template", template);
  card_status (b, what, "Create", "Once it is made, its build is the next card (dev_propose_build).");
  return finish (b);
}

/* build, run and package: a project's card */
typedef enum { CARD_BUILD, CARD_RUN, CARD_PACKAGE } CardKind;

static JsonNode *
propose_job (JsonObject *args, ToolRun *run, CardKind kind, GError **error)
{
  g_autoptr (Project) p = proposal_project (args, run, error);
  g_autoptr (JsonBuilder) b = json_builder_new ();
  g_autoptr (DictateAction) action = NULL;
  g_autofree const char **permissions = NULL, **problems = NULL;
  g_autofree char *named = NULL, *about = NULL, *what = NULL, *perms = NULL;
  gboolean all = FALSE;
  const char *button = NULL, *then = NULL;

  if (!p)
    return NULL;
  named = project_named (p);
  permissions = dict_strv (p->dict, "permissions");
  problems = dict_strv (p->dict, "problems");
  perms = permissions_text (permissions, &all);
  switch (kind)
    {
    case CARD_BUILD:
      about = g_strdup_printf ("the build of %s: it runs on by itself now, dev_job_status says how it went", named);
      action = dictate_action_new ("build an app", _("Build"), NULL, _("Build"), _("Build started"), about, do_build,
                                   p->id, NULL);
      button = "Build";
      then = "It takes a while: dev_job_status says how it went.";
      break;
    case CARD_RUN:
      if (!p->built)
        {
          tool_error (error, "%s is not built yet: prepare its build first (dev_propose_build).", named);
          return NULL;
        }
      about = g_strdup_printf ("running %s as a preview", named);
      action = dictate_action_new ("run an app", _("Run"), NULL, _("Run"), _("Started"), about, do_run, p->id, NULL);
      button = "Run";
      break;
    case CARD_PACKAGE:
      /* devd packages only a valid project, and none of VibeOS's own */
      if (!p->valid)
        {
          g_autofree char *list = g_strjoinv ("; ", (char **) problems);
          g_autofree char *said = clean (list, 400);

          tool_error (error, "%s cannot be packaged until its problems are fixed: %s", named, said);
          return NULL;
        }
      if (!g_ascii_strncasecmp (p->id, "vibeos.", 7))
        {
          tool_error (error, "%s is in VibeOS's own namespace, which is never packaged.", named);
          return NULL;
        }
      about = g_strdup_printf ("making the package of %s: it runs on by itself now, dev_job_status says how it went",
                               named);
      action = dictate_action_new ("package an app", _("Make package"), NULL, _("Make package"),
                                   _("Packaging started"), about, do_package, p->id, NULL);
      button = "Make package";
      then = "Nothing is installed: installing it is a card of its own (dev_propose_install).";
      break;
    }
  dictate_action_set_tap_only (action);
  dictate_action_set_log (action, kind == CARD_BUILD ? "dev_propose_build"
                                  : kind == CARD_RUN ? "dev_propose_run" : "dev_propose_package", NULL);
  card_project (action, p);
  /* a preview gets the permissions it declares; a package declares them for the installed app */
  if (kind != CARD_BUILD)
    dictate_action_add_field (action, _("Permissions"), perms);
  dictate_action_add_field (action, _("Sandbox"), sandbox_text (dict_string (p->dict, "sandbox"), kind == CARD_RUN));
  card_problems (action, p);
  card_notes (action, p, kind != CARD_BUILD && all);
  tool_run_propose (run, action);
  what = g_strdup_printf ("%s of %s", kind == CARD_BUILD ? "the build" : kind == CARD_RUN ? "a preview run"
                                      : "making the package", named);
  json_builder_begin_object (b);
  add_project (b, p, kind != CARD_BUILD ? permissions : NULL, all);
  add_string (b, "sandbox", dict_string (p->dict, "sandbox"));
  card_status (b, what, button, then);
  return finish (b);
}

JsonNode *
tool_dev_propose_build (JsonObject *args, ToolRun *run, GError **error)
{
  return propose_job (args, run, CARD_BUILD, error);
}

JsonNode *
tool_dev_propose_run (JsonObject *args, ToolRun *run, GError **error)
{
  return propose_job (args, run, CARD_RUN, error);
}

JsonNode *
tool_dev_propose_package (JsonObject *args, ToolRun *run, GError **error)
{
  return propose_job (args, run, CARD_PACKAGE, error);
}

JsonNode *
tool_dev_propose_install (JsonObject *args, ToolRun *run, GError **error)
{
  g_autoptr (Project) p = proposal_project (args, run, error);
  g_autoptr (GVariant) package = NULL;
  g_autoptr (JsonBuilder) b = json_builder_new ();
  g_autoptr (DictateAction) action = NULL;
  g_autofree const char **permissions = NULL, **problems = NULL;
  g_autofree char *named = NULL, *about = NULL, *what = NULL, *perms = NULL, *file = NULL, *size = NULL;
  g_autofree char *version = NULL, *name = NULL;
  guint64 bytes = 0;
  gboolean all = FALSE;

  if (!p)
    return NULL;
  named = project_named (p);
  if (!(package = devd_dict (run, DEVD_PACKAGES, "GetPackage", g_variant_new ("(s)", p->id), error)))
    return NULL;
  if (!*dict_string (package, "file"))
    {
      tool_error (error, "%s has no package yet: prepare one first (dev_propose_package).", named);
      return NULL;
    }
  problems = dict_strv (package, "problems");
  if (!dict_bool (package, "valid"))
    {
      g_autofree char *list = g_strjoinv ("; ", (char **) problems);
      g_autofree char *said = clean (list, 400);

      tool_error (error, "%s's package cannot be installed (%s): prepare a new one (dev_propose_package).", named,
                  said);
      return NULL;
    }
  /* what the installed app gets: the permissions its package's desktop file declares */
  permissions = dict_strv (package, "permissions");
  perms = permissions_text (permissions, &all);
  g_variant_lookup (package, "size", "t", &bytes);
  size = g_format_size (bytes);
  name = clean (dict_string (package, "package"), 140);
  version = clean (dict_string (package, "version"), 64);
  file = g_strdup_printf ("%s · %s", name, size);
  about = g_strdup_printf ("handing the package of %s to App Installer, which shows it to the user once more and asks "
                           "for their password", named);
  action = dictate_action_new ("install an app", _("Install"), NULL, _("Install"), _("Handed to App Installer"),
                               about, do_install, p->id, NULL);
  dictate_action_set_tap_only (action);
  dictate_action_set_log (action, "dev_propose_install", NULL);
  dictate_action_add_field (action, _("App"), p->name);
  dictate_action_add_field (action, _("App id"), p->id);
  if (*version)
    dictate_action_add_field (action, _("Version"), version);
  dictate_action_add_field (action, _("Package"), file);
  dictate_action_add_field (action, _("Permissions"), perms);
  dictate_action_add_field (action, _("Next"), _("App Installer asks you once more, with your password"));
  card_notes (action, p, all);
  tool_run_propose (run, action);
  what = g_strdup_printf ("installing the package of %s", named);
  json_builder_begin_object (b);
  add_string (b, "project", p->id);
  add_string (b, "name", p->name);
  add_string (b, "version", version);
  add_string (b, "package", name);
  add_strings (b, "permissions", permissions, 16);
  add_notes (b, p, all);
  card_status (b, what, "Install", "Then App Installer shows it once more and asks for the password: that is theirs "
                                   "to answer, never yours.");
  return finish (b);
}

/* ---------------- a coding agent's session (A13c) ---------------- */

/* a session as GetSession and ListSessions describe it, for the model, with the end of what the agent wrote */
static void
add_session (JsonBuilder *b, ToolRun *run, GVariant *session)
{
  const char *state = dict_string (session, "state"), *stopped_by = dict_string (session, "stopped-by");
  g_autofree char *project = clean (dict_string (session, "project"), 120);
  g_autofree char *name = clean (dict_string (session, "name"), 40);
  g_autofree char *provider = clean (dict_string (session, "provider"), 40);
  g_autofree char *message = clean (dict_string (session, "message"), TEXT_MAX);
  guint32 id = 0;
  gint32 exit_status = -1;
  gint64 started = 0, finished = 0;
  guint64 size = 0;

  g_variant_lookup (session, "id", "u", &id);
  g_variant_lookup (session, "exit-status", "i", &exit_status);
  g_variant_lookup (session, "started", "x", &started);
  g_variant_lookup (session, "finished", "x", &finished);
  g_variant_lookup (session, "output-size", "t", &size);
  add_int (b, "session", id);
  add_string (b, "project", project);
  add_string (b, "agent", name);
  add_string (b, "provider", provider);
  add_string (b, "state", state);
  add_bool (b, "done", job_finished (state));
  /* "user", "dev-mode" (Vibe Dev mode was turned off), "timeout" (an hour) */
  if (*stopped_by)
    add_string (b, "stopped_by", stopped_by);
  if (*message)
    add_string (b, "message", message);
  if (job_finished (state))
    add_int (b, "exit_status", exit_status);
  add_when (b, "started", started);
  add_when (b, "finished", finished);
  add_int (b, "output_size", (gint64) size);
  /* what it wrote last: what it is doing now, or how it ended */
  if (size > 0)
    {
      guint64 from = size > LOG_TAIL ? size - LOG_TAIL : 0, next = 0;
      g_autofree char *tail = read_output (run, DEVD_SESSIONS, "ReadOutput", id, &from, TRUE, LOG_TAIL, &next, NULL);

      if (tail)
        add_string (b, "output_tail", tail);
    }
}

JsonNode *
tool_dev_session_status (JsonObject *args, ToolRun *run, GError **error)
{
  const char *project = tool_arg_string (args, "project");
  gint64 id = tool_arg_int (args, "session", 0);
  g_autoptr (GVariant) session = NULL;
  g_autoptr (JsonBuilder) b = json_builder_new ();

  if (project && !project_arg (args, error))
    return NULL;
  if (id > 0)
    {
      if (id > G_MAXUINT32)
        {
          tool_error (error, "There is no session %" G_GINT64_FORMAT ".", id);
          return NULL;
        }
      if (!(session = devd_dict (run, DEVD_SESSIONS, "GetSession", g_variant_new ("(u)", (guint32) id), error)))
        return NULL;
      if (project && strcmp (dict_string (session, "project"), project))
        {
          tool_error (error, "Session %" G_GINT64_FORMAT " is not one of %s's.", id, project);
          return NULL;
        }
    }
  else
    {
      /* the newest, of the project or of any */
      g_autoptr (GVariant) reply = devd (run, DEVD_SESSIONS, "ListSessions", g_variant_new ("(s)", project ? project : ""),
                                         "(aa{sv})", error);
      g_autoptr (GVariant) list = reply ? g_variant_get_child_value (reply, 0) : NULL;

      if (!list)
        return NULL;
      if (!g_variant_n_children (list))
        {
          json_builder_begin_object (b);
          if (project)
            add_string (b, "project", project);
          add_string (b, "sessions", "none");
          add_string (b, "note", "No coding agent has worked on it yet: dev_propose_session prepares one.");
          return finish (b);
        }
      session = g_variant_get_child_value (list, 0);
    }
  json_builder_begin_object (b);
  add_session (b, run, session);
  add_string (b, "more", "dev_job_log, with the session's number as its job, reads more of what it wrote.");
  return finish (b);
}

/* `text`: the agent's profile, "1" to go on with its last conversation or "0", and the task, each on a line of its
 * own (the task may have more). devd does not ask the user: the card's tap is the asking */
static gboolean
do_session (const char *id, const char *text, GError **error)
{
  g_auto (GStrv) parts = g_strsplit (text, "\n", 3);
  GVariantBuilder options;

  if (g_strv_length (parts) != 3)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "not a session's card");
      return FALSE;
    }
  g_variant_builder_init (&options, G_VARIANT_TYPE_VARDICT);
  if (!strcmp (parts[1], "1"))
    g_variant_builder_add (&options, "{sv}", "continue", g_variant_new_boolean (TRUE));
  return devd_do (DEVD_SESSIONS, "StartSession", g_variant_new ("(sssa{sv})", id, parts[0], parts[2], &options), "(u)",
                  error);
}

/* the agent the model means: `agent` when it named one, else the one installed when there is only one; NULL with
 * what to tell it */
static GVariant *
which_agent (GVariant *profiles, const char *agent, GError **error)
{
  GVariant *found = NULL;
  guint installed = 0;

  if (agent)
    {
      if (!(found = profile_find (profiles, agent)))
        {
          g_autofree char *all = profiles_named (profiles, FALSE);
          g_autofree char *shown = clean (agent, 40);

          tool_error (error, "There is no coding agent \"%s\": the agents are %s.", shown, all);
        }
      return found;
    }
  for (gsize i = 0; i < g_variant_n_children (profiles); i++)
    {
      g_autoptr (GVariant) profile = g_variant_get_child_value (profiles, i);

      if (dict_bool (profile, "installed") && installed++ == 0)
        found = g_variant_ref (profile);
    }
  if (installed == 1)
    return found;
  g_clear_pointer (&found, g_variant_unref);
  if (installed == 0)
    {
      g_autofree char *all = profiles_named (profiles, FALSE);

      tool_error (error, "No coding agent is installed here. Ask the user which one they want (%s): this tool, with "
                         "that agent, says how to install it.", all);
    }
  else
    {
      g_autofree char *mine = profiles_named (profiles, TRUE);

      tool_error (error, "Which coding agent? Ask the user: %s.", mine);
    }
  return NULL;
}

JsonNode *
tool_dev_propose_session (JsonObject *args, ToolRun *run, GError **error)
{
  const char *task = tool_arg_string (args, "task");
  gboolean go_on = tool_arg_bool (args, "continue", FALSE);
  g_autoptr (Project) p = NULL;
  g_autoptr (GVariant) profiles = NULL, profile = NULL, mode = NULL;
  g_autoptr (JsonBuilder) b = json_builder_new ();
  g_autoptr (DictateAction) action = NULL;
  g_autofree char *shown = NULL, *named = NULL, *name = NULL, *provider = NULL, *disclosure = NULL;
  g_autofree char *sent_to = NULL, *title = NULL, *text = NULL, *about = NULL, *what = NULL, *sign_in = NULL;
  gboolean hidden = FALSE;
  guint32 running = 0;

  if (!task)
    {
      tool_error (error, "What the agent should do is missing: ask the user.");
      return NULL;
    }
  /* the card shows the task whole, as it will go: nothing in it the card would show otherwise */
  shown = clean_text (task, PROMPT_MAX, TRUE, &hidden);
  if (hidden || strcmp (shown, task))
    {
      tool_error (error, "The task is longer than %d characters or has characters a card cannot show: write it "
                         "again, shorter and in plain text.", PROMPT_MAX);
      return NULL;
    }
  if (!(p = proposal_project (args, run, error)) || !(profiles = profiles_get (run, error))
      || !(profile = which_agent (profiles, tool_arg_string (args, "agent"), error)))
    return NULL;
  named = project_named (p);
  name = clean (dict_string (profile, "name"), 40);
  provider = clean (dict_string (profile, "provider"), 40);
  if (!dict_bool (profile, "installed"))
    {
      g_autofree char *install = clean (dict_string (profile, "install"), 400);

      tool_error (error, "%s is not installed here, and neither Vibe nor the developer tools install it. Tell the user "
                         "how: %s", name, install);
      return NULL;
    }
  if (go_on && !dict_bool (profile, "can-continue"))
    {
      tool_error (error, "%s cannot go on with its last conversation: leave continue out.", name);
      return NULL;
    }
  /* one session at a time, and only while devd sees Vibe Dev mode on (it reads the same switch) */
  if (!(mode = devd_dict (run, DEVD_SESSIONS, "GetDevMode", NULL, error)))
    return NULL;
  g_variant_lookup (mode, "running", "u", &running);
  if (running)
    {
      tool_error (error, "A coding agent is working already, and only one works at a time: dev_session_status says how "
                         "it goes.");
      return NULL;
    }
  if (!dict_bool (mode, "enabled"))
    {
      tool_error (error, "The developer tools see Vibe Dev mode as off: say so.");
      return NULL;
    }
  /* where the project and the task go: the agent's provider, in devd's own words (A13e) */
  disclosure = clean (dict_string (profile, "disclosure"), 300);
  /* TRANSLATORS: on the card asking a coding agent, when the agent has no sentence of its own; %s is its provider:
   * Anthropic */
  sent_to = *disclosure ? g_strdup (disclosure) : g_strdup_printf (_("%s gets this app's files and the task"),
                                                                   provider);
  /* TRANSLATORS: a card's title; %s is a coding agent: Claude Code */
  title = g_strdup_printf (_("Ask %s"), name);
  text = g_strdup_printf ("%s\n%s\n%s", dict_string (profile, "id"), go_on ? "1" : "0", task);
  about = g_strdup_printf ("asking %s (%s) to work on %s: it works on its own now, dev_session_status says how it "
                           "goes", name, provider, named);
  action = dictate_action_new ("ask a coding agent", title, NULL, _("Ask"), _("Started"), about, do_session, p->id,
                               text);
  dictate_action_set_tap_only (action);
  dictate_action_set_log (action, "dev_propose_session", NULL);
  dictate_action_add_field (action, _("Agent"), name);
  dictate_action_add_field (action, _("App"), p->name);
  dictate_action_add_field (action, _("App id"), p->id);
  dictate_action_add_field (action, _("Task"), task);
  if (go_on)
    dictate_action_add_field (action, _("Goes on"), _("With its last conversation about this app"));
  dictate_action_add_field (action, _("Sent to"), sent_to);
  dictate_action_add_field (action, _("Can change"),
                            !g_strcmp0 (dict_string (p->dict, "sandbox"), "on")
                              ? _("This app's files and the agent's own settings, nothing else of yours")
                              : _("Anything of yours: the sandbox is off"));
  card_notes (action, p, FALSE);
  tool_run_propose (run, action);
  sign_in = clean (dict_string (profile, "sign-in"), 300);
  what = g_strdup_printf ("asking %s to work on %s, the task, and that the app's files and the task go to %s", name,
                          named, provider);
  json_builder_begin_object (b);
  add_string (b, "project", p->id);
  add_string (b, "name", p->name);
  add_string (b, "agent", dict_string (profile, "id"));
  add_string (b, "agent_name", name);
  add_string (b, "provider", provider);
  add_bool (b, "continue", go_on);
  if (*sign_in)
    add_string (b, "sign_in", sign_in);
  add_notes (b, p, FALSE);
  card_status (b, what, "Ask", "Then it works on its own, for up to an hour: dev_session_status says how it goes. You "
                               "cannot see or change its work as it goes.");
  return finish (b);
}
