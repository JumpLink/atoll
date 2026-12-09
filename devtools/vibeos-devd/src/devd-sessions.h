/* Coding-agent sessions (docs/developer/architecture.md, A13c and A13e; D-Bus vibeos.Devd1.Sessions): the user's own
 * coding agent (a profile, devd-profiles.h) working on one project from one prompt, as a job of kind "session".
 *
 * The gate is Vibe Dev mode, the vibeos.Dictate key dev-mode: while it is off no session starts, and turning it off
 * stops every session at once (stopped-by "dev-mode"). Without the key (no Vibe installed) it is off.
 *
 * A session runs in the developer sandbox (vibeos-sandbox dev) and never without it, with the agent's own home
 * (~/.local/share/vibeos/agents/<profile>, devd's) as its home: the project read and write, the agent's home read and
 * write but for its program (ProgramDirs, read-only), the network on, nothing else of the user's. devd installs the
 * agent (InstallAgent: the vendor's installer, in the same sandbox with only the agent's home writable and no project)
 * and signs it in (SignIn: its sign-in command on a terminal, no project); the agent never runs anywhere else. Its session bus is a filter that lets through only devd's tool calls
 * (Projects, Builds, Runtime, Packages, Sdk), which vibeos-dev-mcp, registered with the agent for the session, makes;
 * and devd answers a call from a session for that session's own project only (devd_sessions_caller). One session runs
 * at a time, for an hour at most (VIBEOS_DEVD_SESSION_TIMEOUT, seconds). */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* the Sessions errors of their own (vibeos.Devd1.Error.*); the rest are G_DBUS_ERROR's */
typedef enum {
  DEVD_SESSION_ERROR_DEV_MODE_OFF,  /* vibeos.Devd1.Error.DevModeOff */
  DEVD_SESSION_ERROR_NOT_INSTALLED, /* vibeos.Devd1.Error.NotInstalled */
  DEVD_SESSION_ERROR_BUSY,          /* vibeos.Devd1.Error.Busy */
  DEVD_SESSION_ERROR_NOT_SIGNED_IN, /* vibeos.Devd1.Error.NotSignedIn */
} DevdSessionError;

#define DEVD_SESSION_ERROR (devd_session_error_quark ())
GQuark devd_session_error_quark (void);

typedef struct {
  void (*dev_mode_changed) (gboolean enabled, gpointer data);
  /* "running", then the state it ended in, and who stopped it ("" when nobody did) */
  void (*session_changed)  (guint session, const char *state, const char *stopped_by, gpointer data);
  /* its output is `size` bytes now: at most four times a second */
  void (*session_output)   (guint session, guint64 size, gpointer data);
  /* a sign-in wrote an https link to its provider (the page to sign in at): once each, told to `to` only (its
   * starter's unique bus name) */
  void (*session_link)     (guint session, const char *url, const char *to, gpointer data);
} DevdSessionEvents;

/* reads Vibe Dev mode and watches it */
void      devd_sessions_init     (const DevdSessionEvents *events, gpointer data);
void      devd_sessions_shutdown (void);

/* GetDevMode's a{sv} */
GVariant *devd_sessions_dev_mode (void);
/* ListProfiles' aa{sv} */
GVariant *devd_sessions_profiles (void);
/* StartSession: the session's id (its job's), 0 with `error` */
guint     devd_sessions_start    (const char *project, const char *profile, const char *prompt, GVariant *options,
                                  GError **error);
/* InstallAgent: the profile's installer, in the sandbox with the agent's home as its home and nothing else writable */
guint     devd_sessions_install  (const char *profile, GVariant *options, GError **error);
/* SignIn: the profile's sign-in command on a terminal, in the sandbox with the agent's home (its program read-only);
 * `starter` (a unique bus name on `bus`) is the only one that sees what it writes, and it is stopped when that one
 * leaves the bus */
guint     devd_sessions_sign_in  (const char *profile, GVariant *options, GDBusConnection *bus, const char *starter,
                                  GError **error);
/* SendInput: typed into a running sign-in's terminal, by its starter */
gboolean  devd_sessions_input    (guint session, const char *text, const char *sender, GError **error);
/* whether `sender` may see what session `session` wrote: a sign-in's is its starter's only (none once devd
 * restarted); any other session's, or a job that is not a session, anyone's */
gboolean  devd_sessions_may_see  (guint session, const char *sender);
gboolean  devd_sessions_stop     (guint session, GError **error);
/* GetSession's a{sv}, NULL with `error` (FileNotFound) when there is no such session */
GVariant *devd_sessions_info     (guint session, const char *sender, GError **error);
/* ListSessions' aa{sv}: a project's (NULL or "": every project's), the newest first */
GVariant *devd_sessions_list     (const char *project, const char *sender);
/* whether `job` is a session's */
gboolean  devd_sessions_is_session (guint job);

/* a job ended (the job events): a session's end is told */
void      devd_sessions_job_completed (guint job, const char *state);

/* Whether a D-Bus caller is in a coding agent's session: 0 when it is not, else the session, with its project in
 * *project and whether it has ended in *ended. A caller devd cannot tell (it left before devd asked the bus who it
 * is) is G_MAXUINT, to be refused. */
guint     devd_sessions_caller   (GDBusConnection *bus, const char *sender, char **project, gboolean *ended);

G_END_DECLS
