/* The coding agents' profiles (docs/developer/architecture.md, A13c): what devd needs to install an agent, sign it
 * in and start it on a project, as data. A profile is a key file, <id>.profile in the SDK's agents directory
 * (/usr/share/vibeos-sdk/agents, VIBEOS_SDK_AGENTS), group [Profile]:
 *
 *   Name             what the user sees ("Claude Code", "DeepSeek (OpenCode)")
 *   Agent            the program's own name ("OpenCode")
 *   Provider         who gets the prompts and the project's files ("DeepSeek")
 *   Model            the model asked for ({model}), empty for the agent's own default
 *   Disclosure       the sentence that says so, shown before a first session with it (localized: Disclosure[de]=…)
 *   Install, SignIn  one line each on what installing it and signing in to it do (localized)
 *   InstallWhat      for the install card: what is installed, one line (localized)
 *   InstallFrom      … and where from, one line (localized); where to is the agent's home
 *   Installer        the command that installs it (the vendor's own installer), run in the developer sandbox with the
 *                    agent's home as its home and nothing else writable; {agents} is the SDK's agents directory
 *   Program          where the installer puts its program, ~/ being the agent's home (links in it are followed, in it)
 *   ProgramDirs      its program's files in that home (~/…), read-only whenever the agent itself runs
 *   SignInArguments  the program's arguments for signing in (none: it has no sign-in of its own)
 *   SignedIn         files in its home (~/…) that are there once it is signed in, any of them
 *   SignInDomains    the hosts (and their subdomains) its sign-in links are on: only those are reported
 *   SignInCode       true when its sign-in may ask for a code (or a key) to be pasted in (SendInput)
 *   SignInShowsCode  true when its sign-in shows a code the user enters on the website (a device flow);
 *   SignInCodePattern … then a regular expression whose first group is that code in its output
 *   Arguments        the arguments for a prompt; ContinueArguments to go on with its last conversation (optional)
 *   Environment      NAME=VALUE settings for it (not secrets)
 *
 * The agent's home is devd's, ~/.local/share/vibeos/agents/<id> (devd_agent_home): the agent never runs outside the
 * developer sandbox, not to install it, not to sign in, and never with the user's own home; nothing on PATH or in the
 * user's ~/.local/bin is ever looked at. In Arguments, ContinueArguments and Environment, {prompt} is the prompt (an
 * argument of its own, in the arguments only), {mcp-server} the path of vibeos-dev-mcp (devd's MCP server,
 * registered for the session) and {model} the model. A profile is never code, and never holds a key: a name in
 * Environment that looks like a key, token, secret, password or credential is refused. A profile that is not right is
 * left out, with the reason in the journal. */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef struct {
  char  *id;
  char  *name, *agent, *provider, *model;
  char  *disclosure, *install, *sign_in;
  char  *install_what, *install_from;   /* "" when none */
  char **sign_in_domains;
  gboolean sign_in_code, sign_in_shows_code;
  char  *sign_in_code_pattern;          /* NULL unless sign_in_shows_code */
  char  *program;               /* relative to the agent's home */
  char **program_dirs;          /* the same */
  char **installer;             /* the command; NULL: none */
  char **sign_in_arguments;     /* NULL: none */
  char **signed_in;             /* relative to the agent's home */
  char **arguments, **continue_arguments;
  char **environment;           /* NAME=VALUE */
} DevdProfile;

void         devd_profile_free  (DevdProfile *p);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (DevdProfile, devd_profile_free)

/* every profile that is right, sorted by id (DevdProfile *) */
GPtrArray   *devd_profiles_load (void);
/* one; G_DBUS_ERROR_FILE_NOT_FOUND when there is none of that id (or it is not right) */
DevdProfile *devd_profile_get   (const char *id, GError **error);

/* `path` (relative) in the agent's home `home`, as the sandbox will see it: each link on the way followed, an absolute
 * one in the user's home taken as in the agent's (inside, the agent's home is at the user's home's path); the host
 * path of what it is, or NULL when it is not there or leads out of the agent's home. `program`: a regular,
 * executable file; else a regular file that is not empty. */
char        *devd_profile_resolve (const char *home, const char *path, gboolean program);
/* where its program is on the host (devd_profile_resolve), or NULL: devd has not installed it */
char        *devd_profile_installed (const DevdProfile *p, const char *home);
/* whether one of its SignedIn files is there */
gboolean     devd_profile_signed_in (const DevdProfile *p, const char *home);
/* whether `url` (https://HOST…) is on one of its SignInDomains */
gboolean     devd_profile_sign_in_link (const DevdProfile *p, const char *url);
/* its Installer with {agents} put in; NULL when it has none */
char       **devd_profile_installer (const DevdProfile *p);
/* the sign-in command: its program (at its path inside), then SignInArguments; NULL when it has none */
char       **devd_profile_sign_in (const DevdProfile *p);
/* the command for a session: the program (at its path inside), then the arguments with {prompt}, {mcp-server} and
 * {model} put in; `continue_` the ContinueArguments (NULL when there are none) */
char       **devd_profile_command (const DevdProfile *p, const char *prompt, const char *mcp_server, gboolean continue_);
/* its Environment with {mcp-server} and {model} put in */
char       **devd_profile_environment (const DevdProfile *p, const char *mcp_server);

G_END_DECLS
