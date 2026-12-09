/* dev-mock: vibeos-devd stood in for, for Vibe Dev mode's tools (dictate-tools-dev.c): test-dev.c's, and the private
 * phone agent-eval runs against (agent-eval-mock.c). It answers vibeos.Devd1's methods from devd's own interface file
 * (devtools/vibeos-devd/dbus/vibeos.Devd1.xml, DEVD_XML), so a method or argument that changes there breaks it, for
 * the projects, jobs, logs, packages and coding agents a JSON object describes. What would do something (a project
 * created, a build, a run, a package, an install, a session, a cancel) is recorded and done only as far as a stand-in
 * can: the project is listed, the job or session is there, running. Nothing is built, run or installed, and no agent
 * runs. The coding agents' interface (vibeos.Devd1.Sessions) comes from DEVD_XML once it has it, and until then
 * from the copy in dev-mock.c. */
#pragma once

#include <gio/gio.h>
#include <json-glib/json-glib.h>

G_BEGIN_DECLS

typedef struct _DevMock DevMock;

/* serves vibeos.Devd on `bus` from the thread-default main context of the caller, as `fixture` says:
 *   { "templates": ["basic-gtk"], "sandbox": "on",
 *     "projects": [ { "id": "top.example.notes", "name": "Notes", "version": "1.0", "summary": "…", "built": true,
 *                     "permissions": ["network"], "problems": [],
 *                     "package": { "package": "localapp-top.example.notes", "version": "1.0", "size": 48000,
 *                                  "permissions": ["network"], "valid": true, "problems": [] } } ],
 *     "jobs": [ { "project": "top.example.notes", "kind": "build", "state": "failed", "exit_status": 1,
 *                 "log": "…" } ],
 *     "dev_mode": true, "disclosure": "…", "switch_off": "…",
 *     "profiles": [ { "id": "claude-code", "name": "Claude Code", "provider": "Anthropic", "disclosure": "…",
 *                     "installed": true, "install": "…", "sign-in": "…", "can-continue": true,
 *                     "signed-in": false, "can-install": true, "can-sign-in": true, "sign-in-domains": ["claude.ai"],
 *                     "sign-in-code": true, "sign-in-shows-code": false,
 *                     "install-what": "…", "install-from": "…", "install-to": "…",
 *                     "install_result": "succeeded", "install_message": "…", "sign_in_output": "…",
 *                     "sign_in_links": ["https://…"], "sign_in_shown_code": "…", "sign_in_code": "…",
 *                     "sign_in_polls": 3, "sign_in_ends": "succeeded", "sign_in_message": "…" } ] }
 * A session is a job of kind "session" with "name", "provider", "stopped_by" and "message"; its log is its output.
 * An agent's install or sign-in (InstallAgent, SignIn) is one with "session_kind" too; the profile's keys with
 * underscores say how it goes (dev-mock.c, start_agent ()), and SendInput gives a sign-in its code.
 * (`fixture` is copied). The bus must be a private one: the name taken from someone else is an error */
DevMock *dev_mock_new      (GDBusConnection *bus, JsonObject *fixture);
void     dev_mock_free     (DevMock *self);
/* every call so far, one line each ("GetProject top.example.notes"), or only those that would do something
 * ("CreateProject basic-gtk top.example.notes Notes", "StartBuild top.example.notes"); from any thread */
char    *dev_mock_calls    (DevMock *self, gboolean doing_only);
/* the calls forgotten */
void     dev_mock_forget   (DevMock *self);
/* the name given up (devd not there) or taken again; from any thread */
void     dev_mock_set_present (DevMock *self, gboolean present);

G_END_DECLS
