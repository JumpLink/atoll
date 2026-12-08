# VibeOS App Studio and App Market: architecture and work breakdown

This is the source-level result of the plan's Phase 0 (`vibeos-app-studio-market-plan.html`, 2 December 2026): what
the repository and the store server really contain, the architecture that follows from it, and the work split into
sub-tasks with their order. It replaces the plan's guesses wherever they differ.

## 1. What is already there

| Piece | Where | What it means for the plan |
|---|---|---|
| Software, the store client | `apps/software` | Already talks to the store API (`/api/v1`): catalog, accounts, devices, `/updates/check`. Needs no new package format. |
| App Installer | `apps/installer` | `vibeos.Installer1` on the session bus (`InstallPackage`, `InstallFile`, `RemovePackage`, `SystemUpdate`), over PackageKit and polkit. Refuses to touch `vibeos-*` packages. `InstallFile` is how a locally built `.deb` gets installed. |
| Sandbox | `sandbox` | `vibeos-sandbox` (bubblewrap, xdg-dbus-proxy, the portals' permission store). Ten permissions, `vs-perms.h`: `network location camera microphone contacts calendar phone sms files background`. An app is registered when App Installer installs it, so a market app is sandboxed with no new work. |
| Apt archive | `archive/`, `image/` | One signed archive at `https://vibeos.top/apt`, suite `forky`, components `main` and `system`. Only the keyring and sources file are in the repository; the signing and publishing scripts are not. |
| Store server | `/usr/src/vibeos-store` (Laravel 13, MariaDB, Filament admin, Sanctum tokens) | Has accounts, email verification, devices, reviews, and importers that read VibeOS's own apt repository (desktop file, metainfo). It has **no publisher, submission or build concept**: apps reach it only by being in the apt archive, and their permissions are typed in by an admin (`app/Enums/Permission.php`). |
| Shared libraries | `libvibeos`, `libspongy`, `libtonal` | Material 3 widgets, scroll physics; every app is its own meson project; `debian/rules` builds them in order. |
| Vibe assistant | `apps/vibe` | Exists; integration with devd is Phase 9, not needed first. |

Not in the repository: any SDK, `vibeos-devd`, App Studio, the MCP adapter, the build workers, the signing service.

## 2. Decisions that differ from the plan

1. **Names follow the code, not the plan.** The existing system names are `vibeos.Shell`, `vibeos.Installer1`,
   `vibeos.Wakeup`; objects are `/vibeos/<Name>`. So the daemon is bus name `vibeos.Devd`, object `/vibeos/Devd`,
   interfaces `vibeos.Devd1.Projects`, `.Builds`, `.Runtime` (the plan's `top.vibeos.Devd1`). App ids stay reverse-DNS
   (`vibeos.Terminal` is first-party; a third party uses a domain it controls, `top.vibeos.*` is for first-party and
   verified publishers only).
2. **The market backend extends the existing store server** (`/usr/src/vibeos-store`) instead of being a new service:
   accounts, email verification, tokens, the catalog and the importers are already there. Only the **build worker**
   and the **signing service** are separate processes, because they are separate trust boundaries (plan §9.3).
3. **One permission vocabulary.** Enforcement is the sandbox's ten names, so `vibeos-app.yaml` uses those. The store's
   enum differs (`phone_calls` for `phone`; `photos_media` and `notifications`, which the sandbox does not gate).
   Reconciled in sub-task B6; until then the manifest is the source of truth and the store maps it.
4. **Packages stay ordinary `.deb` files in the existing archive,** in a new component for third-party apps
   (working name `community`), so a user can see and refuse that source and `main`/`system` stay first-party.
5. **Projects are plain files; SQLite holds job history and audit only** (as the plan says), so an agent, the GTK app
   and an editor all see the same project.
6. **Phase 1-2 runs the developer's own project code with the developer's own rights.** Build and preview go through
   the sandbox in A8, before any agent (A9) is allowed to call the daemon. Until then the D-Bus API is for the
   developer's own tools only, and the docs say so.

## 3. Architecture

```
                       DEVICE (session bus, unprivileged)                             SERVER (vibeos.top)
 ┌────────────┐  ┌────────────┐  ┌─────────────────────┐
 │ App Studio │  │  vibe-sdk  │  │ vibeos-dev-mcp       │ ◄── Claude Code / Codex (stdio MCP)
 │  (GTK 4)   │  │   (CLI)    │  │ (MCP -> GDBus)       │
 └─────┬──────┘  └─────┬──────┘  └──────────┬──────────┘
       └───────────────┴────────────────────┘
                       │ GDBus  vibeos.Devd1.{Projects,Builds,Runtime,Packages,Approvals}
              ┌────────▼─────────┐        ┌────────────────────┐
              │   vibeos-devd    │──────► │ meson / ninja       │  build jobs (process groups, timeout, queue of 1)
              │ projects, jobs,  │        │ vibeos-sandbox      │  preview (A8)
              │ SQLite, audit    │──────► │ App Installer       │  vibeos.Installer1.InstallFile (local .deb)
              └────────┬─────────┘        └────────────────────┘
                       │ submit (HTTPS, chunked, token from the store account)
                       ▼
                                          ┌──────────────────────────────────────────────┐
                                          │ store server (Laravel)  /api/v1/submissions   │
                                          │  publishers, ownership, state machine, uploads│
                                          └───────┬──────────────────────────────┬───────┘
                                       job queue  │                              │ catalog import
                                          ┌───────▼────────┐  evidence   ┌───────▼────────┐
                                          │ build worker   │───────────► │ policy engine   │
                                          │ disposable,    │             │ approve/review/ │
                                          │ ARM64, no keys │             │ reject          │
                                          └────────────────┘             └───────┬────────┘
                                                                         approved│ (package + build record)
                                                                         ┌───────▼────────┐
                                                                         │ signing service │ the only holder of keys
                                                                         └───────┬────────┘
                                                                                 ▼
                                                           signed apt archive, component `community`
                                                                                 ▼
                                                   Software (existing) -> App Installer -> sandbox
```

Trust boundaries: (1) device tools vs. the developer's project code; (2) the store API vs. build workers (workers
never see tokens or keys, and submitted code never runs on the API host); (3) workers vs. the signing service.

### Local daemon (this repository, `devtools/`)

```
devtools/
  meson.build                 one meson project `vibeos-devtools` (added to debian/rules' PROJECTS in A7)
  manifest/                   vd-manifest: parse + validate vibeos-app.yaml (libyaml), shared by devd and vibe-sdk
  vibeos-devd/                the daemon: dbus/vibeos.Devd1.xml, src/devd-*.c, units, tests
  vibeos-sdk/                 vibe-sdk CLI, templates/<name>/, schema docs
docs/developer/               this file, the manifest reference, the D-Bus reference
```

- **Manifest** `vibeos-app.yaml`, schema 1: documented in `docs/developer/manifest.md`; validated by `vd-manifest`
  (strict: unknown keys are problems, so an agent's typo is caught locally).
- **Jobs**: `queued -> running -> succeeded | failed | cancelled`. One build at a time (plan §5.7), 15-minute
  timeout, each job in its own process group so cancel and timeout kill `ninja`'s children too. Output goes to a log
  file the client reads by offset (`GetJobLog`), so a slow client never blocks a build. Every job ends with exactly
  one `JobCompleted`; `JobFailed` precedes it when the cause is not the process's exit status.
- **Storage** (XDG): projects `~/.local/share/vibeos/projects/<app id>/`, state and logs
  `~/.local/state/vibeos/devd/`, build dirs `~/.cache/vibeos/devd/build/<app id>/`. `VIBEOS_DEVD_ROOT` moves all of
  it for tests.

## 4. Work breakdown

Tracks A (device tools, this repository), B (store and market, `/usr/src/vibeos-store` plus a worker repository)
and C (documentation and website). Each sub-task lists what it needs and what makes it done.

### Track A: device tools

Status, 8 December 2026: A1-A6 are done and tested on x86-64 (the manifest's tests; the daemon and the command line
end to end on a private bus, including a real build of the template against libvibeos; both under AddressSanitizer
and UBSan). Not yet run on an arm64 device. A7 onwards is open.

| # | Sub-task | Needs | Done when |
|---|---|---|---|
| A1 | Audit and architecture (this file) | | Reviewed |
| A2 | `vd-manifest`: parser, validator, schema doc | | Unit tests: valid, every kind of invalid, hostile YAML (aliases, depth, size) |
| A3 | Template `basic-gtk` (meson, C, desktop, metainfo, icon, manifest, `AGENTS.md`/`CLAUDE.md`) | A2 | A project made from it passes `check`, builds against libvibeos, and starts |
| A4 | `vibeos-devd`: GDBus API, project create/list/validate, build and run jobs, SQLite, audit | A2, A3 | Integration test on a private bus: create, build, log, run, cancel, timeout, restart recovery |
| A5 | `vibe-sdk` CLI: `init check build run log list templates` | A4 | Same test drives the CLI; exit status follows the job |
| A6 | Tests wired into meson | A2-A5 | `meson test` green on x86-64 and arm64 |
| A7 | Packaging: `vibeos-sdk-*`, `vibeos-devd` in `debian/control`, `debian/rules`, changelog | A6 | `dpkg-buildpackage` produces them; the session does not start devd (D-Bus activation only) |
| A8 | Developer sandbox: builds and previews through `vibeos-sandbox` with a developer profile; fail closed | A4 | A project cannot read `~` outside itself; no root; preview uses the app's declared permissions |
| A9 | `vibeos-dev-mcp` (stdio MCP over GDBus) and `AGENTS.md`/`CLAUDE.md`/`CODEX.md` | A8 | Claude Code and Codex each create, build and run an app through it |
| A10 | Packaging and snapshot: `vibe-sdk package` (deb), source snapshot (`.vibeosignore`, secret detection, hashes, zstd, file preview) | A4 | A deb that App Installer installs; a snapshot that excludes secrets and is byte-stable |
| A11 | App Studio (GTK 4, libvibeos): Home, Project, Agent, Build, Preview, Permissions, Publish | A4, A9, A10 | A user creates, builds and launches an app without a terminal |
| A12 | Submission client in devd (`Packages`/market interface): resumable chunked upload, status | A10, B2 | Upload survives a dropped connection |

### Track B: store and market

| # | Sub-task | Needs | Done when |
|---|---|---|---|
| B1 | Publishers: model, verified email (existing accounts), ownership of app ids and namespaces, impersonation rules | | A second publisher cannot claim an existing id |
| B2 | Submissions API (`/api/v1/submissions`): create, chunked PUT with SHA-256, finalize, status/logs/cancel/resubmit, immutable storage, state machine with audit | B1 | Contract in `docs/api.md`; tests for resume, bad hash, expiry, duplicate content |
| B3 | Build worker: disposable ARM64 environment, pinned SDK image, no network or keys, resource limits, logs | B2 | Hostile `meson.build` cannot reach the host, the network or the keys |
| B4 | Validation gates 1-9 and the policy engine (approve / review / reject, evidence kept) | B3, A2 | Fixtures for each outcome; appeal path |
| B5 | Signing service and publication into `community`, withdrawal, rollback | B4 | Workers have no key; a withdrawn app disappears from `/updates/check` |
| B6 | Catalog: publish into the store's catalog with permissions from the manifest (one vocabulary), publisher shown in Software | B5 | App appears in Software with correct permissions and publisher |
| B7 | Developer dashboard on vibeos.top (apps, submissions, reports, profile) | B2 | A publisher tracks a submission without the CLI |

### Track C: documentation

C1 manifest and D-Bus reference (with A2/A4), C2 "create your first app", "develop with Claude Code / Codex",
"publish" guides, C3 validation rules and common failures, C4 website navigation (plan §15.2).

### Order

`A2 -> A3 -> A4 -> A5 -> A6` is the local slice (the plan's MVP steps 1-3). It can be tested on any machine with
meson and GTK 4. `B1 -> B2` can start in parallel because it only needs the manifest's shape. `A10`, `B3`-`B5`, `A12`
complete the MVP's remaining steps (snapshot, upload, clean build, validate, staging archive, install through
Software). `A8` comes before `A9` and before any agent is pointed at the daemon. `A11` last: it is a client of
everything else.

## 5. Open decisions (need the owner)

1. Third-party **app id and package naming** (derive `vibeos-app-<id>`? who may use `top.vibeos.*`?). Needed by B1/A10.
2. Name of the apt **component** for third-party apps, and where the signing keys live. Needed by B5.
3. Which machine runs the **ARM64 build workers**, and whether the store's repository also holds the worker code.
4. Whether the store's permission enum is changed to the sandbox's names, or the manifest keeps a mapping. Needed by B6.
