/* The coding agents' profiles (docs/developer/architecture.md, A13c): what devd needs to start an agent on a project,
 * as data. A profile is a key file, <id>.profile in the SDK's agents directory (/usr/share/vibeos-sdk/agents,
 * VIBEOS_SDK_AGENTS), group [Profile]:
 *
 *   Name             what the user sees ("Claude Code", "DeepSeek (OpenCode)")
 *   Agent            the program's own name ("OpenCode")
 *   Provider         who gets the prompts and the project's files ("DeepSeek")
 *   Model            the model asked for ({model}), empty for the agent's own default
 *   Disclosure       the sentence that says so, shown before a first session with it (localized: Disclosure[de]=…)
 *   Install, SignIn  how the user installs it and signs in to it: devd does neither (localized)
 *   Program          the program's name, looked for on PATH
 *   Places           where else it may be (~/ is the home), in order
 *   ProgramDirs      directories its program's files are in, bound read-only when they exist (beside the program file
 *                    itself, and the node_modules it is in, when it is not the system's)
 *   Arguments        the arguments for a prompt; ContinueArguments to go on with its last conversation (optional)
 *   ConfigDirs       its own configuration and sign-in directories under the home: the session writes them, and only
 *                    a session of this profile has them
 *   Environment      NAME=VALUE settings for it (not secrets)
 *
 * In Arguments, ContinueArguments and Environment, {prompt} is the prompt (an argument of its own, in the arguments
 * only), {mcp-server} the path of vibeos-dev-mcp (devd's MCP server, registered for the session) and {model} the
 * model. A profile is never code, and never holds a key: a name in Environment that looks like a key, token, secret,
 * password or credential is refused, so is a configuration directory that is the home, the user's keys and keyrings,
 * or vibeos-devd's own. A profile that is not right is left out, with the reason in the journal. */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef struct {
  char  *id;
  char  *name, *agent, *provider, *model;
  char  *disclosure, *install, *sign_in;
  char  *program;
  char **places;                /* with the home's path for ~ */
  char **program_dirs;          /* the same */
  char **arguments, **continue_arguments;
  char **config_dirs;           /* absolute */
  char **environment;           /* NAME=VALUE */
} DevdProfile;

void         devd_profile_free  (DevdProfile *p);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (DevdProfile, devd_profile_free)

/* every profile that is right, sorted by id (DevdProfile *) */
GPtrArray   *devd_profiles_load (void);
/* one; G_DBUS_ERROR_FILE_NOT_FOUND when there is none of that id (or it is not right) */
DevdProfile *devd_profile_get   (const char *id, GError **error);

/* where its program is (the real path of the first found: PATH, then Places), or NULL: not installed */
char        *devd_profile_find  (const DevdProfile *p);
/* what the session binds read-only for the program at `program` (devd_profile_find's): nothing for the system's
 * (/usr, /opt), else the file, the node_modules it is in, and the ProgramDirs that exist */
GPtrArray   *devd_profile_program_binds (const DevdProfile *p, const char *program);
/* the command for a session: the program, then the arguments with {prompt}, {mcp-server} and {model} put in;
 * `continue_` the ContinueArguments (NULL when there are none) */
char       **devd_profile_command (const DevdProfile *p, const char *program, const char *prompt, const char *mcp_server,
                                   gboolean continue_);
/* its Environment with {mcp-server} and {model} put in */
char       **devd_profile_environment (const DevdProfile *p, const char *mcp_server);

G_END_DECLS
