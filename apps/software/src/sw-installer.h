/* SwInstaller: what is installed, and installing, updating and uninstalling through App Installer.
 *
 * Software never installs anything itself. Every change goes to App Installer's D-Bus interface, vibeos.Installer1
 * (apps/installer/data/vibeos.Installer1.xml): InstallPackage and RemovePackage start a job, Progress and Finished
 * follow it, Cancel stops it. App Installer asks for the password (the shell's polkit dialog) and puts its own
 * questions in a sheet over Software's window (its "parent-window" option, an xdg-foreign handle). Software never
 * sees a password.
 *
 * Jobs run one at a time, in the order asked: each install takes PackageKit's lock anyway, and one after another the
 * polkit prompts come one after another too. The others wait as "queued". A job outlives the page that started it:
 * Back never cancels one, only the Cancel button does (and only while App Installer still can: not once dpkg runs).
 *
 * What is installed comes from dpkg's status file (sw-dpkg.h), read again whenever it changes. Each change to a
 * package's installed version is announced ("package-changed"), whoever made it.
 *
 * The System update (VibeOS itself) is App Installer's SystemUpdate, one at a time and apart from the jobs: while it
 * runs the jobs wait (none may move what it moves, and each would wait for the package manager's lock anyway). It
 * goes on when Software is closed, or replaced by its own update: at start Software reads the update's state file
 * (/run/vibeos-system-update/status, the helper's) and follows an update that runs, or shows how the last one ended
 * (App Installer's GetSystemUpdate) and whether the phone should restart. When App Installer goes away while it
 * runs, Software follows it again through a new App Installer. */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

typedef enum {
  SW_JOB_INSTALL,
  SW_JOB_UPDATE,
  SW_JOB_REMOVE,
} SwJobKind;

typedef enum {
  SW_JOB_QUEUED,                 /* waiting for the job before it */
  SW_JOB_STARTING,               /* asked App Installer, no answer yet */
  SW_JOB_RUNNING,                /* App Installer is on it: status and percent */
} SwJobState;

typedef struct {
  char       *package;
  char       *name;              /* the app's name, for messages */
  SwJobKind   kind;
  SwJobState  state;
  guint       id;                /* App Installer's job id, 0 until it answered */
  int         percent;           /* 0 to 100, -1 when not known */
  char       *status;            /* App Installer's status id ("downloading"), or NULL */
  gboolean    cancelling;
  char       *version;           /* an update's: the store's version it is to reach (App Installer's "version"), or
                                  * NULL. When the package lists do not have it yet, App Installer refreshes them, and
                                  * when they still do not the job fails as "not available yet", never "done" */
} SwJob;

#define SW_TYPE_INSTALLER (sw_installer_get_type ())
G_DECLARE_FINAL_TYPE (SwInstaller, sw_installer, SW, INSTALLER, GObject)

SwInstaller  *sw_installer_get_default   (void);

/* dpkg's list has been read at least once */
gboolean      sw_installer_is_loaded     (SwInstaller *self);
/* the installed version of `package`, or NULL */
const char   *sw_installer_get_installed (SwInstaller *self, const char *package);
/* package -> version, every installed package */
GHashTable   *sw_installer_get_installed_all (SwInstaller *self);
/* reads dpkg's list again (it is also read whenever it changes) */
void          sw_installer_reload        (SwInstaller *self);

/* the job for `package`, or NULL */
const SwJob  *sw_installer_get_job       (SwInstaller *self, const char *package);
/* every job, in the order they run */
GPtrArray    *sw_installer_get_jobs      (SwInstaller *self);

/* installs (or updates, when it is installed) `package`; `name` names it in messages; App Installer's questions go
 * over `parent`'s window. An update goes to the store's version of it (sw_updates_get), the job's `version`. */
void          sw_installer_install       (SwInstaller *self, const char *package, const char *name,
                                          GtkWidget *parent);
void          sw_installer_remove        (SwInstaller *self, const char *package, const char *name,
                                          GtkWidget *parent);
/* a queued job goes; a running one is asked to stop (Finished follows) */
void          sw_installer_cancel        (SwInstaller *self, const char *package);
/* whether a job can still be stopped (not once dpkg runs) */
gboolean      sw_job_can_cancel          (const SwJob *job);
/* one line for a job: "Queued", "Waiting for your password", "Downloading 45%", "Installing" */
char         *sw_job_describe            (const SwJob *job);

/* ---- the System update ---- */

typedef enum {
  SW_SYSTEM_IDLE,                /* none running, and none ended since the phone started */
  SW_SYSTEM_STARTING,            /* asked App Installer, no answer yet */
  SW_SYSTEM_RUNNING,             /* App Installer is on it: status and percent */
  SW_SYSTEM_DONE,                /* installed; `restart`: the phone should restart to finish */
  SW_SYSTEM_REFUSED,             /* not installed: `message` says why */
  SW_SYSTEM_FAILED,              /* it went wrong, or was cut short: `message` */
} SwSystemPhase;

typedef struct {
  SwSystemPhase phase;
  guint         id;              /* App Installer's job id, 0 when none */
  int           percent;         /* 0 to 100, -1 when not known */
  char         *status;          /* App Installer's status id ("downloading"), or NULL */
  char         *message;         /* one sentence, for DONE, REFUSED and FAILED */
  char         *version;         /* the vibeos version it brings, as Debian writes it ("1:0.1.7"), or NULL */
  gboolean      restart;
} SwSystem;

const SwSystem *sw_installer_get_system   (SwInstaller *self);
/* STARTING or RUNNING */
gboolean      sw_installer_system_busy   (SwInstaller *self);
/* starts the System update, or follows the one running */
void          sw_installer_system_update (SwInstaller *self);
/* one line: "Waiting for your confirmation", "Downloading 42%", "Installing 70%" */
char         *sw_system_describe         (const SwSystem *system);

/* App Installer's GetState: "installed", "available" or "not-installed", and the versions */
typedef void (*SwStateCallback) (const char *state, const char *installed, const char *available,
                                 const char *error, gpointer data);
void          sw_installer_get_state     (SwInstaller *self, const char *package, GCancellable *cancellable,
                                          SwStateCallback callback, gpointer data);

/* The installed app's launcher: the desktop file `app_id` names (the store's ids are AppStream's, usually the
 * desktop file's), else the one the package installs. In a thread; `callback` gets a GAppInfo or NULL. */
typedef void (*SwAppInfoCallback) (GAppInfo *info, gpointer data);
void          sw_installer_find_app      (SwInstaller *self, const char *app_id, const char *package,
                                          GCancellable *cancellable, SwAppInfoCallback callback, gpointer data);
/* starts the app; FALSE if it could not */
gboolean      sw_installer_launch        (GAppInfo *info, GtkWidget *parent);

/* Signals:
 *   "changed" (const char *package)          a job of that package changed, or (NULL) the installed list
 *   "finished" (const char *package, const char *name, SwJobKind kind, const char *result, const char *message)
 *                                            a job ended: App Installer's result (done, cancelled, refused, failed)
 *   "package-changed" (const char *package, const char *old_version, const char *new_version)
 *                                            installed, updated (both versions) or uninstalled (new NULL)
 *   "system-changed" ()                      the System update's phase, status or percent changed */

G_END_DECLS
