/* Jobs: a build (Meson configure, then compile) or a run of the built program. Builds go one at a time, in a queue;
 * each job's process is a process group of its own, so stopping it stops what it started. A job's output is a file,
 * read by offset. Its state is in the database, so it outlives the daemon. */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

typedef struct {
  void (*started)   (guint job, const char *project, const char *kind, gpointer data);
  void (*progress)  (guint job, const char *phase, gpointer data);
  /* the reason, when it is not the program's exit status; comes before `completed` */
  void (*failed)    (guint job, const char *message, gpointer data);
  /* state: succeeded, failed or cancelled */
  void (*completed) (guint job, const char *state, int exit_status, gpointer data);
} DevdJobEvents;

void     devd_jobs_init       (const DevdJobEvents *events, gpointer data);

/* a build of the project: a new job, or the one already queued or running for it. Errors are G_DBUS_ERROR codes. */
guint    devd_jobs_build      (const char *project, GError **error);
/* the built program: a new job, or the one already running; FAILED when it is not built */
guint    devd_jobs_run        (const char *project, GError **error);
gboolean devd_jobs_cancel     (guint job, GError **error);

/* jobs not finished (queued or running): the daemon stays while there are */
guint    devd_jobs_active     (void);
/* stops every job (SIGKILL) and records them as cancelled: the daemon is going */
void     devd_jobs_shutdown   (void);

/* up to 64 KiB of the job's output from `offset`; *next is where to read on */
GBytes  *devd_jobs_log_read   (guint job, guint64 offset, guint64 *next);

G_END_DECLS
