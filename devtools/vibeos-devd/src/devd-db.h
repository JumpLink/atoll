/* The daemon's SQLite database: job history and the audit trail. Projects are not in it, they are files.
 * One connection, used from the main loop only. */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef struct {
  guint   id;
  char   *project;
  char   *kind;           /* "build", "run", "package", "validate", "install" or "session" */
  char   *state;          /* queued, running, succeeded, failed, cancelled */
  int     exit_status;    /* -1 until it has finished */
  gint64  started;        /* Unix seconds, 0 until it has */
  gint64  finished;
} DevdJobRow;

void        devd_job_row_free   (DevdJobRow *row);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (DevdJobRow, devd_job_row_free)

gboolean    devd_db_open        (const char *path, GError **error);
void        devd_db_close       (void);
/* Jobs a stopped daemon left queued or running are failed, and the processes it left (a build in its own process
 * group outlives a daemon that was killed) are killed, if they are still the processes it started: how many jobs. */
guint       devd_db_recover     (void);
/* the job's process now: its pid, and when that process started (devd_process_start), to tell it from a later one
 * that got the same pid */
void        devd_db_job_set_pid (guint id, int pid, guint64 start);
/* the process's start time in clock ticks since boot (/proc/<pid>/stat), 0 when there is no such process */
guint64     devd_process_start  (int pid);

/* a new job, queued: its id (0 on a database error) */
guint       devd_db_job_add     (const char *project, const char *kind);
void        devd_db_job_update  (guint id, const char *state, int exit_status, gint64 started, gint64 finished);
DevdJobRow *devd_db_job_get     (guint id);
/* a project's jobs, the newest first, at most `limit` (DevdJobRow *) */
GPtrArray  *devd_db_jobs_of     (const char *project, guint limit);

/* a coding agent's session: the job it is, the profile it was started with (its id, name and provider then), and
 * how it ended: who stopped it ("", "user", "dev-mode", "timeout") and why, for the user */
typedef struct {
  guint  job;
  char  *profile, *name, *provider;
  char  *stopped_by, *message;
  char  *kind;                  /* "agent", "install", "sign-in" */
} DevdSessionRow;

void            devd_session_row_free (DevdSessionRow *row);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (DevdSessionRow, devd_session_row_free)

void            devd_db_session_add  (guint job, const char *kind, const char *profile, const char *name,
                                      const char *provider);
void            devd_db_session_end  (guint job, const char *stopped_by, const char *message);
DevdSessionRow *devd_db_session_get  (guint job);
/* the sessions of a project (NULL: every project), the newest first, at most `limit`: their job ids (guint) */
GArray         *devd_db_sessions_of  (const char *project, guint limit);

/* one line in the audit trail: what happened, to which project, and a few words more */
void        devd_db_audit       (const char *event, const char *project, const char *detail);

G_END_DECLS
