/* inst-system: VibeOS's System update as App Installer runs it, and the guard that keeps app installs out of it.
 *
 * The update is the root helper vibeos-system-update (helper/; what it does, step by step, is written there). It
 * takes nothing from App Installer but the go: what moves is worked out on the phone, from apt. App Installer
 *   - asks the helper whether the battery allows it (check-power: at least 30 %, or a charger), before any password;
 *   - starts it through pkexec (polkit action org.vibeos.system-update: the lock screen's PIN pad or pattern). The
 *     helper runs the update in a transient system unit and returns at once, so the update goes on when App
 *     Installer, Software or the shell stop while their own packages are replaced;
 *   - follows the helper's state file, /run/vibeos-system-update/status, which the helper replaces whole at each
 *     step. Anyone who comes later (App Installer started again, Software opened again) reads where it is, and a
 *     SystemUpdate call while one runs follows that one: nothing is started twice.
 *   - when the state stops changing for a minute, asks the helper whether its unit still runs (alive): an update
 *     killed without a word ends as "failed".
 *
 * The guard (inst_system_index): the packages of the VibeOS archive's system component belong to the System update
 * and move only with it. An app's install or update (inst-job.c) whose dry run would update one of them is refused,
 * "Needs the system update first", whatever the store says. The component is apt's own index of it (the helper's
 * index), matched by exact name and version: PackageKit's package ids cannot tell it, as the archive's Release has no
 * Suite (aptcc then calls every package of it "local").
 *
 * No GTK here: the tests link it alone. */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* what the helper's state file says */
typedef struct {
  char     *state;      /* "" (none since the phone started), starting, checking, downloading, installing, done,
                           refused, failed, interrupted, planned */
  int       percent;    /* 0 to 100 */
  char     *phase;      /* plan, keyring, download, system, device */
  char     *reason;     /* refused, failed: battery, space, network, removal, missing, held, resolve, dpkg,
                           interrupted */
  char     *names;      /* the packages the reason is about, space-separated */
  char     *version;    /* the vibeos version the update brings */
  gboolean  restart;    /* the phone should restart to finish */
  guint64   size;       /* the download, bytes */
} InstSystemStatus;

/* reads the state file (TRUE), or leaves `status` empty (FALSE: no update since the phone started) */
gboolean    inst_system_status_read  (InstSystemStatus *status);
/* parses a state file's text */
void        inst_system_status_parse (InstSystemStatus *status, const char *text);
void        inst_system_status_clear (InstSystemStatus *status);
/* done, refused, failed, interrupted, planned: the update is not running */
gboolean    inst_system_state_final  (const char *state);
/* the API's Progress status for a running state ("checking", "downloading", "installing", "starting") */
const char *inst_system_status_id    (const InstSystemStatus *status);
/* the API's Finished for a final state: result ("done", "refused", "failed") and one sentence for the user */
const char *inst_system_result       (const InstSystemStatus *status);
char       *inst_system_message      (const InstSystemStatus *status);

/* the guard: "NAME VERSION" of every package of the system component (an empty set without one) */
GHashTable *inst_system_index        (void);
/* the first package of `packages` (InstPkPackage *) the dry run would update or downgrade to a version of `index`,
 * or NULL */
const char *inst_system_index_hit    (GHashTable *index, GPtrArray *packages);

/* For the tests: the helper (default LIBEXECDIR/vibeos-system-update), what runs it as root (default "pkexec"; NULL
 * runs it directly), the state file (default /run/vibeos-system-update/status), and how often it is read (ms). */
void        inst_system_set_paths    (const char *helper, const char *as_root, const char *status_path,
                                      guint poll_ms, guint quiet_ms);

/* ---- the job ----------------------------------------------------------------------------------------------------
 * One System update as an API job: start it (or follow the one running), follow it to the end. */
#define INST_TYPE_SYSTEM_JOB (inst_system_job_get_type ())
G_DECLARE_FINAL_TYPE (InstSystemJob, inst_system_job, INST, SYSTEM_JOB, GObject)

InstSystemJob *inst_system_job_new        (guint id);
/* the battery, then pkexec, then the state file; or, when an update runs already, the state file alone */
void           inst_system_job_start      (InstSystemJob *self);
/* stops it while it waits for the password (pkexec goes); not once the update runs: FALSE */
gboolean       inst_system_job_cancel     (InstSystemJob *self);
guint          inst_system_job_get_id     (InstSystemJob *self);
int            inst_system_job_get_percent (InstSystemJob *self);
/* the API's Progress status: "starting", "waiting-for-auth", "checking", "downloading", "installing" */
const char    *inst_system_job_get_status (InstSystemJob *self);
gboolean       inst_system_job_is_finished (InstSystemJob *self);
/* finished: "done", "cancelled", "refused", "failed", and the sentence */
const char    *inst_system_job_get_result  (InstSystemJob *self);
const char    *inst_system_job_get_message (InstSystemJob *self);
/* the last state read */
const InstSystemStatus *inst_system_job_get_state (InstSystemJob *self);

/* Signals: "changed" () when the percent or the status changes; "finished" () once */

G_END_DECLS
