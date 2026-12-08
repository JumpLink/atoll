# Developing for VibeOS

- [Architecture and work breakdown](architecture.md): what App Studio, the SDK and the market are made of, and the
  order they are built in.
- [vibeos-app.yaml](manifest.md): the manifest every project has.
- The daemon's D-Bus interface is documented in `devtools/vibeos-devd/dbus/vibeos.Devd1.xml`.

## Try the tools from a source checkout

`devtools/` is one meson project: the manifest library, `vibeos-devd`, `vibe-sdk` and the project templates. It needs
`libyaml`, SQLite, GLib, and (to build a project made from `basic-gtk`) GTK 4 and libvibeos. The daemon runs every
project's code in the developer sandbox, `vibeos-sandbox` from this repository's top-level project (it needs
bubblewrap and user namespaces), and in a scope of the user's systemd with resource caps.

```sh
meson setup build . && ninja -C build sandbox/vibeos-sandbox      # the sandbox, from the top-level project
meson setup build-devtools devtools
ninja -C build-devtools
VIBEOS_SANDBOX=$PWD/build/sandbox/vibeos-sandbox meson test -C build-devtools
```

The test runs the daemon with the command line on a private bus, with the sandbox `VIBEOS_SANDBOX` names; without a
sandbox that can run (no user namespaces, in a chroot) or without the user's systemd, the jobs run with that part off
and its own tests are skipped.

To use it on a session bus without installing, with the source tree's templates:

```sh
export VIBEOS_SDK_TEMPLATES=$PWD/devtools/vibeos-sdk/templates VIBEOS_SANDBOX=$PWD/build/sandbox/vibeos-sandbox
build-devtools/vibeos-devd/vibeos-devd &
build-devtools/vibeos-sdk/vibe-sdk init top.example.notes --name "Vibe Notes"
build-devtools/vibeos-sdk/vibe-sdk check top.example.notes
build-devtools/vibeos-sdk/vibe-sdk build top.example.notes
build-devtools/vibeos-sdk/vibe-sdk run --follow top.example.notes
```

Installed (the `vibeos-sdk` package, with `vibeos-devd` and `vibeos-sdk-templates`), the daemon is D-Bus activated by
the first call and leaves after five idle minutes. Nothing in the session starts it.

How a project's code runs (architecture, §3 and A8): a build in `vibeos-sandbox dev` (the project read-only, its build
directory writable, no network, nothing else of yours), a project with Meson wraps fetched first in a step of its own
with the network and only its `subprojects/` writable, a preview in `vibeos-sandbox run` with the permissions its
manifest declares, and each step in a systemd user scope with a memory limit, a task limit and a low CPU weight.
Without the sandbox or the user manager the daemon refuses to build or run, and says why.

Environment of the daemon (never settable over the bus): `VIBEOS_DEVD_ROOT` keeps everything it owns under one
directory, `VIBEOS_SDK_TEMPLATES` names the templates, `VIBEOS_DEVD_BUILD_TIMEOUT` (seconds, default 900) limits a
build, `VIBEOS_DEVD_IDLE` (seconds, default 300, 0 for never) is how long it waits. `VIBEOS_SANDBOX` names the
`vibeos-sandbox` to use, `VIBEOS_DEVD_SANDBOX_RO` adds read-only directories to a build's sandbox (a library prefix
outside `/usr`, colon-separated). `VIBEOS_DEVD_SANDBOX=off` and `VIBEOS_DEVD_CAPS=off` turn the sandbox and the caps
off: only for your own code; each job's log says so at the top, and the audit trail records it.
`VIBEOS_DEVD_MEMORY_MAX`, `VIBEOS_DEVD_SWAP_MAX`, `VIBEOS_DEVD_TASKS_MAX` and `VIBEOS_DEVD_CPU_WEIGHT` change the caps.
