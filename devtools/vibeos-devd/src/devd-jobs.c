#include "devd-jobs.h"

#include "devd-caps.h"
#include "devd-db.h"
#include "devd-paths.h"
#include "devd-project.h"
#include "devd-sandbox.h"

#include <errno.h>
#include <fcntl.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define DEFAULT_TIMEOUT_S  900          /* a build gets 15 minutes */
#define KILL_AFTER_S       5            /* SIGTERM, then SIGKILL this much later */
#define LOG_CHUNK          (64 * 1024)

typedef struct {
  guint        id;
  char        *project;
  gboolean     is_build;
  GPtrArray   *steps;          /* GStrv, one process each, made when the job starts */
  GPtrArray   *phases;         /* the name of each step */
  guint        step;
  char        *cwd;
  char        *src, *build;    /* the project's directory and its build directory */
  char       **permissions;    /* a run: what its manifest declares */
  GSubprocess *proc;
  guint        timeout_id, kill_id;
  gboolean     cancelled, timed_out;
  gint64       started;
} Job;

static struct {
  DevdJobEvents events;
  gpointer      data;
  GHashTable   *jobs;          /* id -> Job, queued or running */
  GQueue        queue;         /* builds waiting (Job *) */
  Job          *building;      /* the build running */
} J;

static void start_job (Job *job);
static char *own_subprojects (const char *src, GError **error);
static void begin_build (Job *job);
static void finish (Job *job, const char *state, int exit_status);

void
devd_jobs_init (const DevdJobEvents *events, gpointer data)
{
  J.events = *events;
  J.data = data;
  if (!J.jobs)
    J.jobs = g_hash_table_new (g_direct_hash, g_direct_equal);
}

static void
job_free (Job *job)
{
  g_clear_pointer (&job->steps, g_ptr_array_unref);
  g_clear_pointer (&job->phases, g_ptr_array_unref);
  g_clear_object (&job->proc);
  if (job->timeout_id)
    g_source_remove (job->timeout_id);
  if (job->kill_id)
    g_source_remove (job->kill_id);
  g_free (job->project);
  g_free (job->cwd);
  g_free (job->src);
  g_free (job->build);
  g_strfreev (job->permissions);
  g_free (job);
}

guint
devd_jobs_active (void)
{
  return J.jobs ? g_hash_table_size (J.jobs) : 0;
}

static Job *
find_for (const char *project, gboolean is_build)
{
  GHashTableIter it;
  gpointer key, value;

  g_hash_table_iter_init (&it, J.jobs);
  while (g_hash_table_iter_next (&it, &key, &value)) {
    Job *job = value;

    if (job->is_build == is_build && !strcmp (job->project, project))
      return job;
  }
  return NULL;
}

static void
log_line (guint id, const char *text)
{
  g_autofree char *path = devd_log_path (id);
  int fd = g_open (path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);

  if (fd >= 0) {
    if (write (fd, text, strlen (text)) < 0)
      g_debug ("cannot write %s: %s", path, g_strerror (errno));
    close (fd);
  }
}

/* whether the job's log is empty or ends a line (or went back to its start, as a progress bar does): a step's
 * command goes on a line of its own */
static gboolean
log_ends_line (guint id)
{
  g_autofree char *path = devd_log_path (id);
  int fd = g_open (path, O_RDONLY | O_CLOEXEC, 0);
  struct stat st;
  char last = '\n';

  if (fd < 0)
    return TRUE;
  if (fstat (fd, &st) == 0 && st.st_size > 0 && pread (fd, &last, 1, st.st_size - 1) != 1)
    last = '\n';
  close (fd);
  return last == '\n' || last == '\r';
}

/* the command as a shell would take it, for the log: a word with a space or a quote in it (or none at all) quoted */
static char *
command_line (char **argv)
{
  GString *out = g_string_new (NULL);

  for (int i = 0; argv[i]; i++) {
    const char *a = argv[i];

    if (i)
      g_string_append_c (out, ' ');
    if (*a && a[strspn (a, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_@%+=:,./-")] == '\0') {
      g_string_append (out, a);
    } else {
      g_autofree char *quoted = g_shell_quote (a);

      g_string_append (out, quoted);
    }
  }
  return g_string_free (out, FALSE);
}

/* ---- the processes --------------------------------------------------------------------------------------------- */

/* in the step's process, before it becomes the step: its own session (signal_group), and the kernel's first choice
 * when the phone runs out of memory (devd-caps.h) */
static void
new_session (gpointer data)
{
  setsid ();
  devd_caps_in_child ();
}

static void
signal_group (Job *job, int sig)
{
  const char *id = job->proc ? g_subprocess_get_identifier (job->proc) : NULL;

  if (id && atoi (id) > 1)
    kill (-atoi (id), sig);
}

static gboolean
on_kill (gpointer data)
{
  Job *job = data;

  job->kill_id = 0;
  signal_group (job, SIGKILL);
  return G_SOURCE_REMOVE;
}

/* SIGTERM now, SIGKILL if it is still there a moment later */
static void
stop_process (Job *job)
{
  signal_group (job, SIGTERM);
  if (!job->kill_id)
    job->kill_id = g_timeout_add_seconds (KILL_AFTER_S, on_kill, job);
}

static gboolean
on_timeout (gpointer data)
{
  Job *job = data;

  job->timeout_id = 0;
  job->timed_out = TRUE;
  stop_process (job);
  return G_SOURCE_REMOVE;
}

static void
on_step_done (GObject *source, GAsyncResult *result, gpointer data)
{
  Job *job = data;
  int status;

  g_subprocess_wait_finish (G_SUBPROCESS (source), result, NULL);
  if (g_subprocess_get_if_exited (job->proc))
    status = g_subprocess_get_exit_status (job->proc);
  else
    status = -g_subprocess_get_term_sig (job->proc);
  g_clear_object (&job->proc);
  if (job->kill_id) {
    g_source_remove (job->kill_id);
    job->kill_id = 0;
  }

  if (status == 0 && !job->cancelled && !job->timed_out && job->step + 1 < job->steps->len) {
    job->step++;
    start_job (job);
    return;
  }
  finish (job, NULL, status);
}

/* runs the job's current step; a failure to start it ends the job */
static void
start_job (Job *job)
{
  GStrv raw = job->steps->pdata[job->step];
  const char *phase = job->phases->pdata[job->step];
  g_auto (GStrv) sandboxed = NULL;
  g_auto (GStrv) argv = NULL;
  g_autofree char *path = devd_log_path (job->id);
  g_autofree char *dir = devd_logs_dir ();
  g_autofree char *command = NULL;
  g_autofree char *header = NULL;
  g_autoptr (GSubprocessLauncher) launcher = NULL;
  GError *error = NULL;
  int fd;

  /* everything of the project's runs through the developer sandbox (devd-sandbox.h), in a scope with the resource
   * caps (devd-caps.h), or does not run */
  if (!job->is_build)
    sandboxed = devd_sandbox_wrap_run (job->project, raw, job->src, job->build, job->permissions, &error);
  else if (!strcmp (phase, "fetch")) {
    g_autofree char *subprojects = own_subprojects (job->src, &error);

    sandboxed = subprojects ? devd_sandbox_wrap_fetch (raw, job->src, subprojects, &error) : NULL;
  } else
    sandboxed = devd_sandbox_wrap_build (raw, job->src, job->build, &error);
  if (sandboxed) {
    g_autofree char *description = g_strdup_printf ("vibeos-devd job %u: %s of %s (%s)", job->id,
                                                    job->is_build ? "build" : "run", job->project, phase);

    argv = devd_caps_wrap (sandboxed, description, &error);
  }
  if (!argv) {
    log_line (job->id, error->message);
    log_line (job->id, "\n");
    if (J.events.failed)
      J.events.failed (job->id, error->message, J.data);
    g_clear_error (&error);
    finish (job, "failed", 126);
    return;
  }
  if (job->step == 0 && !devd_sandbox_enabled ()) {
    log_line (job->id, "[the developer sandbox is off: this runs with your own rights]\n");
    devd_db_audit ("sandbox-off", job->project, job->is_build ? "build" : "run");
  }
  if (job->step == 0 && !devd_caps_enabled ()) {
    log_line (job->id, "[the resource limits are off: this may use all of the memory and the processor]\n");
    devd_db_audit ("caps-off", job->project, job->is_build ? "build" : "run");
  }
  command = command_line (argv);
  header = g_strdup_printf ("%s$ %s\n", log_ends_line (job->id) ? "" : "\n", command);

  if (g_mkdir_with_parents (dir, 0700) != 0 ||
      (fd = g_open (path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600)) < 0) {
    g_autofree char *message = g_strdup_printf ("cannot write the log %s: %s", path, g_strerror (errno));

    if (J.events.failed)
      J.events.failed (job->id, message, J.data);
    finish (job, "failed", 1);
    return;
  }
  if (write (fd, header, strlen (header)) < 0)
    g_debug ("cannot write %s", path);

  launcher = g_subprocess_launcher_new (G_SUBPROCESS_FLAGS_STDERR_MERGE);
  g_subprocess_launcher_take_stdout_fd (launcher, fd);
  g_subprocess_launcher_set_stdin_file_path (launcher, "/dev/null");
  g_subprocess_launcher_set_cwd (launcher, job->cwd);
  g_subprocess_launcher_set_child_setup (launcher, new_session, NULL, NULL);
  job->proc = g_subprocess_launcher_spawnv (launcher, (const char *const *) argv, &error);
  if (!job->proc) {
    g_autofree char *message = g_strdup_printf ("cannot start %s: %s", argv[0], error->message);

    g_clear_error (&error);
    log_line (job->id, message);
    log_line (job->id, "\n");
    if (J.events.failed)
      J.events.failed (job->id, message, J.data);
    finish (job, "failed", 127);
    return;
  }
  {
    const char *pid = g_subprocess_get_identifier (job->proc);

    if (pid)
      devd_db_job_set_pid (job->id, atoi (pid), devd_process_start (atoi (pid)));
  }
  if (J.events.progress && job->phases->len > 1)
    J.events.progress (job->id, job->phases->pdata[job->step], J.data);
  g_subprocess_wait_async (job->proc, NULL, on_step_done, job);
}

static int
build_timeout (void)
{
  const char *t = g_getenv ("VIBEOS_DEVD_BUILD_TIMEOUT");

  return t ? atoi (t) : DEFAULT_TIMEOUT_S;
}

static void
start_next_build (void)
{
  Job *next;

  if (J.building || !(next = g_queue_pop_head (&J.queue)))
    return;
  begin_build (next);
}

/* The job's state is named when it was stopped, failed to start or timed out; NULL: from the exit status */
static void
finish (Job *job, const char *state, int exit_status)
{
  g_autofree char *footer = NULL;
  const char *final_state = state;
  gint64 now = g_get_real_time () / G_USEC_PER_SEC;
  guint id = job->id;

  if (job->timed_out) {
    g_autofree char *message = g_strdup_printf ("the job ran for more than %d s and was stopped", build_timeout ());

    if (J.events.failed)
      J.events.failed (id, message, J.data);
    final_state = "failed";
  } else if (job->cancelled) {
    final_state = "cancelled";
  } else if (!state && exit_status < 0) {
    /* a signal devd did not send: the resource caps' (devd-caps.h) out-of-memory stop, or another program's */
    g_autofree char *message =
      devd_caps_enabled ()
        ? g_strdup_printf ("the job was stopped by signal %d: a job that uses more memory or more tasks than its limits "
                           "allow is stopped", -exit_status)
        : g_strdup_printf ("the job was stopped by signal %d", -exit_status);

    log_line (id, message);
    log_line (id, "\n");
    if (J.events.failed)
      J.events.failed (id, message, J.data);
    final_state = "failed";
  } else if (!final_state) {
    final_state = exit_status == 0 ? "succeeded" : "failed";
  }
  footer = g_strdup_printf ("[%s, exit status %d]\n", final_state, exit_status);
  log_line (id, footer);
  devd_db_job_update (id, final_state, exit_status, job->started, now);
  devd_db_audit (final_state, job->project, job->is_build ? "build" : "run");

  g_hash_table_remove (J.jobs, GUINT_TO_POINTER (id));
  g_queue_remove (&J.queue, job);
  if (J.building == job)
    J.building = NULL;
  if (J.events.completed)
    J.events.completed (id, final_state, exit_status, J.data);
  job_free (job);
  start_next_build ();
}

/* ---- starting jobs --------------------------------------------------------------------------------------------- */

static void
add_step (Job *job, const char *phase, ...)
{
  GPtrArray *argv = g_ptr_array_new ();
  va_list ap;
  const char *arg;

  va_start (ap, phase);
  while ((arg = va_arg (ap, const char *)))
    g_ptr_array_add (argv, g_strdup (arg));
  va_end (ap);
  g_ptr_array_add (argv, NULL);
  g_ptr_array_add (job->steps, g_ptr_array_free (argv, FALSE));
  g_ptr_array_add (job->phases, g_strdup (phase));
}

/* The project's subprojects directory, when it is one of its own: a directory, not a link, whose real path is the
 * project's own followed by "subprojects". The fetch step binds it writable by its path, so it is looked at again right
 * before that step starts. NULL with the reason otherwise. */
static char *
own_subprojects (const char *src, GError **error)
{
  g_autofree char *path = g_build_filename (src, "subprojects", NULL);
  g_autofree char *real_src = realpath (src, NULL);
  g_autofree char *real = realpath (path, NULL);
  g_autofree char *expected = real_src ? g_build_filename (real_src, "subprojects", NULL) : NULL;
  GStatBuf st;

  if (g_lstat (path, &st) != 0 || !S_ISDIR (st.st_mode) || !real || !expected || strcmp (real, expected) != 0) {
    g_set_error_literal (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                         "subprojects is not a directory of the project's own (a link?): Meson's wraps are fetched "
                         "into the project's own subprojects directory only");
    return NULL;
  }
  return g_steal_pointer (&path);
}

/* Whether the project has Meson wraps (subprojects/<name>.wrap): 0 none, 1 some (`dir` is its subprojects directory),
 * -1 a subprojects that is not its own (the reason in `error`) */
static int
wraps_of (const char *src, char **dir, GError **error)
{
  g_autofree char *path = g_build_filename (src, "subprojects", NULL);
  g_autoptr (GDir) d = NULL;
  const char *name;
  GStatBuf st;

  *dir = NULL;
  if (g_lstat (path, &st) != 0)
    return 0;
  if (!(*dir = own_subprojects (src, error)))
    return -1;
  if ((d = g_dir_open (path, 0, NULL)))
    while ((name = g_dir_read_name (d))) {
      g_autofree char *wrap = g_build_filename (path, name, NULL);

      if (g_str_has_suffix (name, ".wrap") && g_lstat (wrap, &st) == 0 && S_ISREG (st.st_mode))
        return 1;
    }
  g_clear_pointer (dir, g_free);
  return 0;
}

/* What a build does now: fetch the wraps when the project has any (with the network; devd-sandbox.h), configure when
 * there is no build directory yet, then compile, both offline. A project without wraps builds as it always has.
 * (devd_jobs_build has refused a subprojects directory that is not the project's own.) */
static void
plan_build (Job *job, const char *src, const char *build)
{
  g_autofree char *ninja = g_build_filename (build, "build.ninja", NULL);
  g_autofree char *subprojects = NULL;
  gboolean wraps = wraps_of (src, &subprojects, NULL) > 0;

  job->cwd = g_strdup (src);
  job->src = g_strdup (src);
  job->build = g_strdup (build);
  if (wraps)
    add_step (job, "fetch", "meson", "subprojects", "download", "--sourcedir", src, NULL);
  if (!g_file_test (ninja, G_FILE_TEST_EXISTS)) {
    if (wraps)
      add_step (job, "configure", "meson", "setup", "--wrap-mode=nodownload", build, src, NULL);
    else
      add_step (job, "configure", "meson", "setup", build, src, NULL);
  }
  add_step (job, "compile", "meson", "compile", "-C", build, NULL);
}

static Job *
job_new (const char *project, gboolean is_build)
{
  Job *job = g_new0 (Job, 1);

  job->project = g_strdup (project);
  job->is_build = is_build;
  job->steps = g_ptr_array_new_with_free_func ((GDestroyNotify) g_strfreev);
  job->phases = g_ptr_array_new_with_free_func (g_free);
  job->id = devd_db_job_add (project, is_build ? "build" : "run");
  if (!job->id) {
    job_free (job);
    return NULL;
  }
  g_hash_table_insert (J.jobs, GUINT_TO_POINTER (job->id), job);
  return job;
}

static void
mark_started (Job *job)
{
  job->started = g_get_real_time () / G_USEC_PER_SEC;
  devd_db_job_update (job->id, "running", -1, job->started, 0);
  if (J.events.started)
    J.events.started (job->id, job->project, job->is_build ? "build" : "run", J.data);
}

/* a build begins: it is the one running, its clock starts */
static void
begin_build (Job *job)
{
  int timeout = build_timeout ();

  J.building = job;
  mark_started (job);
  if (timeout > 0)
    job->timeout_id = g_timeout_add_seconds (timeout, on_timeout, job);
  start_job (job);
}

guint
devd_jobs_build (const char *project, GError **error)
{
  g_autofree char *src = devd_project_path (project, error);
  g_autofree char *build = NULL;
  g_autofree char *meson = NULL;
  g_autofree char *subprojects = NULL;
  Job *job;
  guint id;

  if (!src)
    return 0;
  if ((job = find_for (project, TRUE)))
    return job->id;
  meson = g_build_filename (src, "meson.build", NULL);
  if (!g_file_test (meson, G_FILE_TEST_IS_REGULAR)) {
    g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "%s has no meson.build", project);
    return 0;
  }
  /* nothing is queued that could not run as it must */
  if (!devd_sandbox_check (error) || !devd_caps_check (error))
    return 0;
  if (wraps_of (src, &subprojects, error) < 0)
    return 0;
  build = devd_build_dir (project);
  if (g_mkdir_with_parents (build, 0700) != 0) {
    g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "cannot make %s: %s", build, g_strerror (errno));
    return 0;
  }
  if (!(job = job_new (project, TRUE))) {
    g_set_error_literal (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "cannot record the job in the database");
    return 0;
  }
  id = job->id;
  plan_build (job, src, build);
  devd_db_audit ("build", project, NULL);
  /* it begins now, or when the build before it is done; `job` may be gone once it has begun */
  if (J.building)
    g_queue_push_tail (&J.queue, job);
  else
    begin_build (job);
  return id;
}

guint
devd_jobs_run (const char *project, GError **error)
{
  g_autofree char *dir = devd_project_path (project, error);
  g_autofree char *exe = NULL;
  Job *job;
  guint id;

  if (!dir)
    return 0;
  if ((job = find_for (project, FALSE)))
    return job->id;
  if (!devd_sandbox_check (error) || !devd_caps_check (error))
    return 0;
  exe = devd_project_executable (project, error);
  if (!exe)
    return 0;
  if (!g_file_test (exe, G_FILE_TEST_IS_REGULAR) || !g_file_test (exe, G_FILE_TEST_IS_EXECUTABLE)) {
    g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "%s is not built: build it first", project);
    return 0;
  }
  if (!(job = job_new (project, FALSE))) {
    g_set_error_literal (error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "cannot record the job in the database");
    return 0;
  }
  id = job->id;
  {
    g_autoptr (VdManifest) m = devd_project_manifest (project, NULL);

    job->permissions = m ? g_strdupv (m->permissions) : g_new0 (char *, 1);
  }
  job->src = g_strdup (dir);
  job->build = devd_build_dir (project);
  job->cwd = g_steal_pointer (&dir);
  add_step (job, "run", exe, NULL);
  devd_db_audit ("run", project, NULL);
  mark_started (job);
  start_job (job);               /* `job` may be gone after this */
  return id;
}

gboolean
devd_jobs_cancel (guint id, GError **error)
{
  Job *job = J.jobs ? g_hash_table_lookup (J.jobs, GUINT_TO_POINTER (id)) : NULL;

  if (!job) {
    g_autoptr (DevdJobRow) row = devd_db_job_get (id);

    if (!row)
      g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FILE_NOT_FOUND, "there is no job %u", id);
    return row != NULL;           /* a finished job: nothing to stop */
  }
  job->cancelled = TRUE;
  if (job->proc)
    stop_process (job);
  else
    finish (job, "cancelled", -1);   /* queued: never started */
  return TRUE;
}

void
devd_jobs_shutdown (void)
{
  GList *ids;

  if (!J.jobs)
    return;
  ids = g_hash_table_get_keys (J.jobs);
  for (GList *l = ids; l; l = l->next) {
    Job *job = g_hash_table_lookup (J.jobs, l->data);

    if (!job)
      continue;
    job->cancelled = TRUE;
    signal_group (job, SIGKILL);
    log_line (job->id, "[the daemon stopped]\n");
    devd_db_job_update (job->id, "cancelled", -1, job->started, g_get_real_time () / G_USEC_PER_SEC);
  }
  g_list_free (ids);
}

GBytes *
devd_jobs_log_read (guint id, guint64 offset, guint64 *next)
{
  g_autofree char *path = devd_log_path (id);
  g_autofree guint8 *buffer = g_malloc (LOG_CHUNK);
  int fd = g_open (path, O_RDONLY | O_CLOEXEC, 0);
  ssize_t n = 0;

  if (fd >= 0) {
    n = pread (fd, buffer, LOG_CHUNK, (off_t) offset);
    close (fd);
  }
  if (n < 0)
    n = 0;
  *next = offset + (guint64) n;
  return g_bytes_new (buffer, (gsize) n);
}
