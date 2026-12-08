# Developing for VibeOS

- [Architecture and work breakdown](architecture.md): what App Studio, the SDK and the market are made of, and the
  order they are built in.
- [vibeos-app.yaml](manifest.md): the manifest every project has.
- The daemon's D-Bus interface is documented in `devtools/vibeos-devd/dbus/vibeos.Devd1.xml`.

## Try the tools from a source checkout

`devtools/` is one meson project: the manifest library, `vibeos-devd`, `vibe-sdk` and the project templates. It needs
`libyaml`, SQLite, GLib, and (to build a project made from `basic-gtk`) GTK 4 and libvibeos.

```sh
meson setup build-devtools devtools
ninja -C build-devtools
meson test -C build-devtools          # the manifest's tests, and the daemon with the command line on a private bus
```

To use it on a session bus without installing, with the source tree's templates:

```sh
export VIBEOS_SDK_TEMPLATES=$PWD/devtools/vibeos-sdk/templates
build-devtools/vibeos-devd/vibeos-devd &
build-devtools/vibeos-sdk/vibe-sdk init top.example.notes --name "Vibe Notes"
build-devtools/vibeos-sdk/vibe-sdk check top.example.notes
build-devtools/vibeos-sdk/vibe-sdk build top.example.notes
build-devtools/vibeos-sdk/vibe-sdk run --follow top.example.notes
```

Installed, the daemon is D-Bus activated by the first call and leaves after five idle minutes.

Environment: `VIBEOS_DEVD_ROOT` keeps everything the daemon owns under one directory, `VIBEOS_SDK_TEMPLATES` names the
templates, `VIBEOS_DEVD_BUILD_TIMEOUT` (seconds, default 900) limits a build, `VIBEOS_DEVD_IDLE` (seconds, default 300,
0 for never) is how long it waits.

**This version builds and runs a project's code with your own rights**, outside the sandbox. It is for your own
projects, through your own tools. Do not point anything else at it yet (an agent, a downloaded project): the developer
sandbox (A8 in the architecture) comes first.
