/* VibeOS's System update in App Installer (inst-system.h) */
#include "inst-system.h"
#include "inst-pk.h"

#include <glib/gi18n.h>
#include <string.h>

#ifndef SYSTEM_UPDATE_HELPER
#define SYSTEM_UPDATE_HELPER "/usr/libexec/vibeos-system-update"
#endif
#define STATUS_PATH "/run/vibeos-system-update/status"

/* pkexec's own exit codes: the dialog was dismissed; not authorized (or no agent to ask) */
#define PKEXEC_DISMISSED 126
#define PKEXEC_REFUSED   127

static char *helper_path, *root_runner, *status_path;
static gboolean paths_set;
static guint poll_ms = 500;
/* no change for this long: is the unit still there? */
static guint quiet_ms = 60000;

void
inst_system_set_paths (const char *helper, const char *as_root, const char *status, guint poll, guint quiet)
{
  g_free (helper_path);
  g_free (root_runner);
  g_free (status_path);
  helper_path = g_strdup (helper);
  root_runner = g_strdup (as_root);
  status_path = g_strdup (status);
  poll_ms = poll ? poll : 500;
  quiet_ms = quiet ? quiet : 60000;
  paths_set = TRUE;
}

static const char *
helper (void)
{
  return helper_path ? helper_path : SYSTEM_UPDATE_HELPER;
}

static const char *
runner (void)
{
  return paths_set ? root_runner : "pkexec";
}

/* ---- the state file ------------------------------------------------------------------------------------------- */

void
inst_system_status_clear (InstSystemStatus *s)
{
  g_free (s->state);
  g_free (s->phase);
  g_free (s->reason);
  g_free (s->names);
  g_free (s->version);
  memset (s, 0, sizeof *s);
}

void
inst_system_status_parse (InstSystemStatus *s, const char *text)
{
  g_auto (GStrv) lines = g_strsplit (text ? text : "", "\n", -1);

  inst_system_status_clear (s);
  for (guint i = 0; lines[i]; i++)
    {
      char *eq = strchr (lines[i], '=');
      const char *value;

      if (!eq)
        continue;
      *eq = '\0';
      value = eq + 1;
      if (!strcmp (lines[i], "state"))
        g_set_str (&s->state, value);
      else if (!strcmp (lines[i], "percent"))
        s->percent = CLAMP ((int) g_ascii_strtoll (value, NULL, 10), 0, 100);
      else if (!strcmp (lines[i], "phase"))
        g_set_str (&s->phase, value);
      else if (!strcmp (lines[i], "reason"))
        g_set_str (&s->reason, value);
      else if (!strcmp (lines[i], "names"))
        g_set_str (&s->names, value);
      else if (!strcmp (lines[i], "version"))
        g_set_str (&s->version, value);
      else if (!strcmp (lines[i], "restart"))
        s->restart = !strcmp (value, "yes");
      else if (!strcmp (lines[i], "size"))
        s->size = g_ascii_strtoull (value, NULL, 10);
    }
  if (!s->state)
    s->state = g_strdup ("");
}

gboolean
inst_system_status_read (InstSystemStatus *s)
{
  g_autofree char *text = NULL;

  if (!g_file_get_contents (status_path ? status_path : STATUS_PATH, &text, NULL, NULL))
    {
      inst_system_status_parse (s, "");
      return FALSE;
    }
  inst_system_status_parse (s, text);
  return TRUE;
}

gboolean
inst_system_state_final (const char *state)
{
  static const char *const finals[] = { "done", "refused", "failed", "interrupted", "planned", NULL };

  return state && g_strv_contains (finals, state);
}

const char *
inst_system_status_id (const InstSystemStatus *s)
{
  if (!g_strcmp0 (s->state, "downloading") || !g_strcmp0 (s->state, "installing")
      || !g_strcmp0 (s->state, "checking"))
    return s->state;
  return "starting";
}

const char *
inst_system_result (const InstSystemStatus *s)
{
  if (!g_strcmp0 (s->state, "done") || !g_strcmp0 (s->state, "planned"))
    return "done";
  if (!g_strcmp0 (s->state, "refused"))
    return "refused";
  return "failed";
}

/* "a, b and c" of the first three names, then how many more */
static char *
names_text (const char *names)
{
  g_auto (GStrv) list = g_strsplit (names ? names : "", " ", -1);
  guint n = 0;

  for (guint i = 0; list[i]; i++)
    if (*list[i])
      list[n++] = list[i];
    else
      g_free (list[i]);
  list[n] = NULL;
  if (n == 0)
    return g_strdup ("");
  if (n == 1)
    return g_strdup (list[0]);
  if (n == 2)
    /* TRANSLATORS: two package names */
    return g_strdup_printf (_("%s and %s"), list[0], list[1]);
  if (n == 3)
    /* TRANSLATORS: three package names */
    return g_strdup_printf (_("%s, %s and %s"), list[0], list[1], list[2]);
  /* TRANSLATORS: three package names, then how many more */
  return g_strdup_printf (g_dngettext (NULL, "%s, %s, %s and %u more", "%s, %s, %s and %u more", n - 3),
                          list[0], list[1], list[2], n - 3);
}

char *
inst_system_message (const InstSystemStatus *s)
{
  const char *reason = s->reason ? s->reason : "";
  g_autofree char *names = names_text (s->names);
  const char *version = s->version && *s->version ? s->version : NULL;
  g_autofree char *shown = NULL;

  /* "1:0.1.7": the epoch only orders versions, nobody reads it */
  if (version)
    shown = g_strdup (strchr (version, ':') ? strchr (version, ':') + 1 : version);
  if (!g_strcmp0 (s->state, "done") || !g_strcmp0 (s->state, "planned"))
    {
      if (!s->restart)
        return g_strdup (_("VibeOS is up to date."));
      /* TRANSLATORS: %s is VibeOS's version, 0.1.7 */
      return shown ? g_strdup_printf (_("VibeOS %s is installed. Restart the phone to finish."), shown)
                   : g_strdup (_("The system update is installed. Restart the phone to finish."));
    }
  if (!strcmp (reason, "battery"))
    /* xgettext:no-c-format */
    return g_strdup (_("The battery is too low for a system update. Charge it to at least 30 % or connect the "
                       "charger, then try again."));
  if (!strcmp (reason, "space"))
    return g_strdup (_("There is not enough free space for the system update. Free up some space, then try again."));
  if (!strcmp (reason, "network"))
    return g_strdup (_("The system update could not be downloaded. Check the internet connection and try again."));
  if (!strcmp (reason, "removal") && *names)
    /* TRANSLATORS: %s names packages ("vibeos-navi") */
    return g_strdup_printf (_("The system update would remove %s, so it was not installed. Try again later: a "
                              "corrected update will follow."), names);
  if (!strcmp (reason, "missing") && *names)
    return g_strdup_printf (_("Part of the system update is not available yet (%s). Try again later."), names);
  if (!strcmp (reason, "held") && *names)
    return g_strdup_printf (_("%s is kept at its version on this phone, and the system update would have to change "
                              "it. It was not installed."), names);
  if (!strcmp (reason, "resolve"))
    return g_strdup (_("The system update does not fit the software on this phone now, so it was not installed. "
                       "Try again later."));
  if (!strcmp (reason, "dpkg"))
    return g_strdup (_("Installing the system update went wrong. Restart the phone: it finishes what it can, and "
                       "then you can install the update again."));
  if (!strcmp (reason, "interrupted") || !g_strcmp0 (s->state, "interrupted"))
    return g_strdup (_("The last system update was cut short. The phone finished what it could; install the update "
                       "again to complete it."));
  return g_strdup (_("The system update went wrong. Try again later."));
}

/* ---- the guard ------------------------------------------------------------------------------------------------ */

GHashTable *
inst_system_index (void)
{
  const char *argv[] = { helper (), "index", NULL };
  GHashTable *index = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  g_autofree char *out = NULL;
  g_auto (GStrv) lines = NULL;
  int status = 0;

  if (!g_file_test (argv[0], G_FILE_TEST_IS_EXECUTABLE)
      || !g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, &status, NULL)
      || !g_spawn_check_wait_status (status, NULL) || !out)
    return index;
  lines = g_strsplit (out, "\n", -1);
  for (guint i = 0; lines[i]; i++)
    if (*g_strstrip (lines[i]) && strchr (lines[i], ' '))
      g_hash_table_add (index, g_strdup (lines[i]));
  return index;
}

const char *
inst_system_index_hit (GHashTable *index, GPtrArray *packages)
{
  for (guint i = 0; index && g_hash_table_size (index) && packages && i < packages->len; i++)
    {
      InstPkPackage *p = g_ptr_array_index (packages, i);
      g_autofree char *key = NULL;

      if (p->info != INST_PK_INFO_UPDATING && p->info != INST_PK_INFO_DOWNGRADING)
        continue;
      key = g_strdup_printf ("%s %s", p->name, p->version);
      if (g_hash_table_contains (index, key))
        return p->name;
    }
  return NULL;
}

/* ---- the job -------------------------------------------------------------------------------------------------- */

struct _InstSystemJob {
  GObject           parent_instance;
  guint             id;
  InstSystemStatus  state;
  const char       *status;     /* the API's status */
  int               percent;
  gboolean          finished;
  const char       *result;
  char             *message;
  GSubprocess      *proc;       /* check-power, pkexec start, or alive */
  GCancellable     *cancellable;
  guint             poll;
  char             *last_text;  /* the state file as last read */
  gint64            last_change;
  gboolean          asking;     /* pkexec runs: the password */
};

G_DEFINE_FINAL_TYPE (InstSystemJob, inst_system_job, G_TYPE_OBJECT)

enum { CHANGED, FINISHED, N_SIGNALS };
static guint signals[N_SIGNALS];

static void
inst_system_job_dispose (GObject *object)
{
  InstSystemJob *self = INST_SYSTEM_JOB (object);

  g_cancellable_cancel (self->cancellable);
  g_clear_handle_id (&self->poll, g_source_remove);
  g_clear_object (&self->proc);
  G_OBJECT_CLASS (inst_system_job_parent_class)->dispose (object);
}

static void
inst_system_job_finalize (GObject *object)
{
  InstSystemJob *self = INST_SYSTEM_JOB (object);

  inst_system_status_clear (&self->state);
  g_clear_object (&self->cancellable);
  g_free (self->message);
  g_free (self->last_text);
  G_OBJECT_CLASS (inst_system_job_parent_class)->finalize (object);
}

static void
inst_system_job_class_init (InstSystemJobClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = inst_system_job_dispose;
  G_OBJECT_CLASS (klass)->finalize = inst_system_job_finalize;
  signals[CHANGED] = g_signal_new ("changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 0);
  signals[FINISHED] = g_signal_new ("finished", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                    G_TYPE_NONE, 0);
}

static void
inst_system_job_init (InstSystemJob *self)
{
  self->cancellable = g_cancellable_new ();
  self->status = "starting";
  self->percent = -1;
  inst_system_status_parse (&self->state, "");
}

InstSystemJob *
inst_system_job_new (guint id)
{
  InstSystemJob *self = g_object_new (INST_TYPE_SYSTEM_JOB, NULL);

  self->id = id;
  return self;
}

guint inst_system_job_get_id (InstSystemJob *self) { return self->id; }
int inst_system_job_get_percent (InstSystemJob *self) { return self->percent; }
const char *inst_system_job_get_status (InstSystemJob *self) { return self->status; }
gboolean inst_system_job_is_finished (InstSystemJob *self) { return self->finished; }
const char *inst_system_job_get_result (InstSystemJob *self) { return self->result; }
const char *inst_system_job_get_message (InstSystemJob *self) { return self->message; }
const InstSystemStatus *inst_system_job_get_state (InstSystemJob *self) { return &self->state; }

static void
set_progress (InstSystemJob *self, const char *status, int percent)
{
  if (self->finished || (!g_strcmp0 (status, self->status) && percent == self->percent))
    return;
  self->status = status;
  self->percent = percent;
  g_signal_emit (self, signals[CHANGED], 0);
}

static void
finish (InstSystemJob *self, const char *result, char *message)
{
  if (self->finished)
    {
      g_free (message);
      return;
    }
  self->finished = TRUE;
  self->result = result;
  g_free (self->message);
  self->message = message;
  g_clear_handle_id (&self->poll, g_source_remove);
  g_cancellable_cancel (self->cancellable);
  g_message ("system update: %s: %s", result, message);
  g_signal_emit (self, signals[FINISHED], 0);
}

static void
finish_from_state (InstSystemJob *self)
{
  finish (self, inst_system_result (&self->state), inst_system_message (&self->state));
}

static void on_alive (GObject *source, GAsyncResult *result, gpointer data);

/* is the update's unit still there? (the helper's alive; on_alive ends the job when it is not) */
static void
check_alive (InstSystemJob *self)
{
  const char *argv[] = { helper (), "alive", NULL };
  g_autoptr (GError) error = NULL;

  if (self->proc || self->finished)
    return;
  self->last_change = g_get_monotonic_time ();
  self->proc = g_subprocess_newv (argv, G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, &error);
  if (self->proc)
    g_subprocess_wait_check_async (self->proc, self->cancellable, on_alive, g_object_ref (self));
}

/* the state file, read again; finished (the timeout removed by finish) on a final state */
static gboolean
poll_state (gpointer data)
{
  InstSystemJob *self = data;
  g_autofree char *text = NULL;

  if (!g_file_get_contents (status_path ? status_path : STATUS_PATH, &text, NULL, NULL))
    text = g_strdup ("");
  if (g_strcmp0 (text, self->last_text))
    {
      g_free (self->last_text);
      self->last_text = g_steal_pointer (&text);
      self->last_change = g_get_monotonic_time ();
      inst_system_status_parse (&self->state, self->last_text);
      if (inst_system_state_final (self->state.state))
        {
          finish_from_state (self);
          return G_SOURCE_REMOVE;
        }
      set_progress (self, inst_system_status_id (&self->state), self->state.percent);
    }
  else if (g_get_monotonic_time () - self->last_change > (gint64) quiet_ms * 1000)
    check_alive (self);   /* quiet for a while */
  return G_SOURCE_CONTINUE;
}

static void
on_alive (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (InstSystemJob) self = data;
  g_autoptr (GError) error = NULL;
  gboolean alive = g_subprocess_wait_check_finish (G_SUBPROCESS (source), result, &error);

  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;
  g_clear_object (&self->proc);
  if (alive || self->finished)
    return;
  /* the last word, in case it came just now */
  poll_state (self);
  if (!self->finished)
    {
      inst_system_status_parse (&self->state, "state=interrupted\nreason=interrupted\n");
      finish_from_state (self);
    }
}

static void
follow (InstSystemJob *self)
{
  g_clear_pointer (&self->last_text, g_free);
  self->last_change = g_get_monotonic_time ();
  if (!self->poll)
    self->poll = g_timeout_add (poll_ms, poll_state, self);
  poll_state (self);
}

static void
on_started (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (InstSystemJob) self = data;
  g_autoptr (GError) error = NULL;
  int status;

  if (!g_subprocess_wait_finish (G_SUBPROCESS (source), result, &error))
    {
      if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        finish (self, "failed", g_strdup (_("The system update could not be started.")));
      else if (!self->finished)
        finish (self, "cancelled", g_strdup (_("The system update was not started.")));
      return;
    }
  self->asking = FALSE;
  g_clear_object (&self->proc);
  status = g_subprocess_get_if_exited (G_SUBPROCESS (source)) ? g_subprocess_get_exit_status (G_SUBPROCESS (source))
                                                               : -1;
  if (status == 0)
    {
      set_progress (self, "starting", 0);
      follow (self);
    }
  else if (status == PKEXEC_DISMISSED && runner ())
    finish (self, "cancelled", g_strdup (_("The system update was not started.")));
  else if (status == PKEXEC_REFUSED && runner ())
    finish (self, "refused", g_strdup (_("The system update needs the phone's owner to confirm it, and that was not "
                                         "possible.")));
  else
    finish (self, "failed", g_strdup (_("The system update could not be started.")));
}

static void
run_start (InstSystemJob *self)
{
  g_autoptr (GError) error = NULL;
  g_autoptr (GPtrArray) argv = g_ptr_array_new ();

  if (runner ())
    g_ptr_array_add (argv, (gpointer) runner ());
  g_ptr_array_add (argv, (gpointer) helper ());
  g_ptr_array_add (argv, (gpointer) "start");
  g_ptr_array_add (argv, NULL);
  self->proc = g_subprocess_newv ((const char *const *) argv->pdata, G_SUBPROCESS_FLAGS_NONE, &error);
  if (!self->proc)
    {
      g_warning ("could not run %s: %s", helper (), error->message);
      finish (self, "failed", g_strdup (_("The system update could not be started.")));
      return;
    }
  self->asking = TRUE;
  set_progress (self, "waiting-for-auth", -1);
  g_subprocess_wait_async (self->proc, self->cancellable, on_started, g_object_ref (self));
}

static void
on_power (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (InstSystemJob) self = data;
  g_autoptr (GError) error = NULL;
  gboolean ok = g_subprocess_wait_check_finish (G_SUBPROCESS (source), result, &error);

  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    {
      if (!self->finished)
        finish (self, "cancelled", g_strdup (_("The system update was not started.")));
      return;
    }
  g_clear_object (&self->proc);
  if (!ok && g_error_matches (error, G_SPAWN_EXIT_ERROR, 1))
    {
      inst_system_status_parse (&self->state, "state=refused\nreason=battery\n");
      finish_from_state (self);
      return;
    }
  /* the helper could not tell (any other failure): its own run checks the power again */
  run_start (self);
}

void
inst_system_job_start (InstSystemJob *self)
{
  const char *argv[] = { helper (), "check-power", NULL };
  g_autoptr (GError) error = NULL;
  InstSystemStatus now = { 0 };

  inst_system_status_read (&now);
  if (*now.state && !inst_system_state_final (now.state))
    {
      /* one runs already (started from here before, or by another App Installer): follow it, and make sure it is
       * still there (the file outlives an update killed without a word, until the phone restarts) */
      inst_system_status_clear (&now);
      set_progress (self, "starting", -1);
      follow (self);
      check_alive (self);
      return;
    }
  inst_system_status_clear (&now);
  set_progress (self, "starting", -1);
  self->proc = g_subprocess_newv (argv, G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE,
                                  &error);
  if (!self->proc)
    {
      g_warning ("could not run %s: %s", helper (), error->message);
      finish (self, "failed", g_strdup (_("The system update could not be started: App Installer's helper is "
                                          "missing.")));
      return;
    }
  g_subprocess_wait_check_async (self->proc, self->cancellable, on_power, g_object_ref (self));
}

gboolean
inst_system_job_cancel (InstSystemJob *self)
{
  if (self->finished)
    return TRUE;
  if (self->poll)
    return FALSE;   /* it runs: dpkg is not stopped halfway */
  if (self->proc && self->asking)
    g_subprocess_force_exit (self->proc);  /* pkexec goes, and with it the password dialog */
  else if (self->proc)
    g_cancellable_cancel (self->cancellable);
  return TRUE;
}
