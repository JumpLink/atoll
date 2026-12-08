# Coding agents

A coding agent (Claude Code, Codex, OpenCode or any other that speaks MCP) makes a VibeOS app on the device through
**vibeos-dev-mcp**, an MCP server the agent's client starts. It does nothing itself: each of its tools is a call to
vibeos-devd, the development daemon that App Studio and `vibe-sdk` use too, so an agent can do exactly what they can
and no more. The agent edits the project's files with its own file tools; the MCP tools create projects, check,
build, run, package and install them, and read the SDK's documents.

```
/usr/libexec/vibeos-dev-mcp      (package vibeos-sdk)
```

It speaks MCP over stdio: one JSON-RPC message per line on stdin and stdout. It answers clients of MCP 2026-07-28,
which name the protocol version in each request's `_meta` and may ask `server/discover`, and clients of the earlier
revisions (2025-11-25, 2025-06-18, 2025-03-26, 2024-11-05), which start with `initialize`. It has tools only: no
resources, prompts or sampling.

## Registering it

Each client keeps its own list of MCP servers. What follows is from each client's documentation as it stood on
8 December 2026; it has not been run against the clients themselves, which need the user's own account.

### Claude Code

```sh
claude mcp add --transport stdio vibeos -- /usr/libexec/vibeos-dev-mcp
```

The server is then the user's in this directory only (the default scope, `local`). `--scope user` makes it the
user's in every directory; `--scope project` writes it into `.mcp.json` at the project's root, to share with the
project, and Claude Code asks before it uses a server from that file. `claude mcp list` and `claude mcp get vibeos`
show it, and `/mcp` inside Claude Code shows its state and tools.

### Codex

```sh
codex mcp add vibeos -- /usr/libexec/vibeos-dev-mcp
```

or by hand, in `~/.codex/config.toml` (or a project's `.codex/config.toml`, which Codex reads in trusted projects
only):

```toml
[mcp_servers.vibeos]
command = "/usr/libexec/vibeos-dev-mcp"
```

`codex mcp list` shows it, and `/mcp` in Codex's terminal UI. Codex waits 60 seconds for a tool by default
(`tool_timeout_sec`); no tool here takes longer than 30 (see `vibe_job_status`).

### OpenCode

```sh
opencode mcp add vibeos -- /usr/libexec/vibeos-dev-mcp
```

(`--global` for every project; `opencode mcp list` shows it). OpenCode's documentation gives this configuration for
it, in `opencode.jsonc`:

```jsonc
{
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "servers": {
      "vibeos": { "type": "local", "command": ["/usr/libexec/vibeos-dev-mcp"] }
    }
  }
}
```

This shape was not checked against the OpenCode release VibeOS pins (docs/developer/architecture.md in VibeOS's
sources): prefer `opencode mcp add`, which writes what the installed version reads.

## The tools

Long work is a job: the tool that starts it returns a job id at once, `vibe_job_status` says how it is doing (and
with `wait_seconds`, up to 30, waits for it to finish), and `vibe_job_logs` reads its output by byte offset.

| Tool | What it does |
|---|---|
| `vibe_project_list` | the projects on the device, and the templates |
| `vibe_project_create` | a new project from a template (`basic-gtk`); returns its directory |
| `vibe_project_info` | a project's details: directory, built, valid, permissions, problems, whether the sandbox is on |
| `vibe_project_check` | every problem with the manifest and the files |
| `vibe_build_start` | a build (Meson, Ninja) in the developer sandbox: a job |
| `vibe_app_launch` | runs the built app as a preview, with only its declared permissions: a job, whose log is its output |
| `vibe_job_status` | a job's state, exit status and log size; the end of the log when it failed |
| `vibe_job_logs` | a job's output from an offset (at most 64 KiB a read), or its last bytes (`tail`) |
| `vibe_job_cancel` | stops a job |
| `vibe_job_list` | a project's jobs, the newest first |
| `vibe_sdk_search` | lines of the SDK's documents and templates with every word of a query |
| `vibe_sdk_read` | one document (`docs/manifest.md`) or template file (`templates/basic-gtk/src/main.c`); without a path, the list |
| `vibe_package_create` | the project as an installable `.deb`: a job |
| `vibe_package_validate` | checks the package made last again: a job |
| `vibe_package_info` | the package made last, and whether it can be installed |
| `vibe_package_install` | hands the package to App Installer, which asks the user: a job |

The owner's plan names `vibe_build_status`, `vibe_build_logs` and `vibe_sdk_example`; they are `vibe_job_status`,
`vibe_job_logs` (for every kind of job, not only builds) and `vibe_sdk_read` on a template's file. The tests,
screenshots and App Market tools of the plan are not here yet; a client that asks for a `vibe_market_` tool is told
that nothing was sent anywhere.

The usual loop:

1. `vibe_project_create` with an app id (`top.example.notes`), then edit the files in the directory it returns.
2. `vibe_project_check` until it has no problems.
3. `vibe_build_start`, then `vibe_job_status` with `wait_seconds` until `done`; on a failure, its `log_tail`, or
   `vibe_job_logs`.
4. `vibe_app_launch` to see it run; `vibe_job_cancel` to stop it.
5. `vibe_package_create`, `vibe_package_info`, and `vibe_package_install` when the user wants it installed.

## What an agent may and may not do

- The tools take app ids, job ids and SDK document paths only, and check each one: an app id is what the manifest
  allows (never a path), a document path is inside the SDK's documents or templates. No tool reads or writes a
  project's files: the agent's own file tools do, inside the project's directory.
- A build, a preview and a package's steps run in the developer sandbox: the project read-only, the build directory
  writable, no network (a project's Meson wraps are fetched in a step of their own, before the build), none of the
  user's other files, with memory, task and processor limits. A preview and the installed app get exactly the
  permissions `vibeos-app.yaml` declares.
- Nothing is installed without the user. `vibe_package_install` hands the package to App Installer, which shows the
  user what it is and asks for the password; the job waits for the answer, and a refusal is a failed job.

## Packages

`vibe_package_create` configures the project a second time for `/usr`, compiles it and lets Meson install it into a
staging tree, all in the sandbox. vibeos-devd then checks that tree: only the app's own files, in the places an app's
files go (its programs in `/usr/bin`, by names the system does not have already, its private files under
`/usr/lib/<package>`, `/usr/libexec/<package>` and `/usr/share/<app id>`, and its desktop file, metainfo, icons,
translations and settings schema under their app id); no set-id files, no links out of the package, no maintainer
scripts. A file in a place the system reads (systemd, D-Bus, autostart, polkit…) is refused. The desktop file, the
metainfo and an icon are required.

The desktop file gets `X-VibeOS-Permissions` from the manifest's `permissions:` (empty when it declares none: a desktop
file without the key would get them all), which is what vibeos-sandbox registers the installed app with. dpkg-deb
makes the package; dpkg-shlibdeps (from dpkg-dev) names the libraries it needs, and lintian, when it is installed,
gives its advice, which does not stop anything.

The package is named `localapp-` and the app id in lower case: `top.example.notes` is
`localapp-top.example.notes`, version the manifest's `app.version`. This name is provisional (architecture.md §6, in
VibeOS's sources) and never one of VibeOS's own. An app id in VibeOS's own namespace (`vibeos.*`) is not packaged.

From the command line the same is `vibe-sdk package`, `vibe-sdk package --check` and `vibe-sdk install`.
