# atoll-sim: Atoll's session without a phone

GNOME Shell Mobile in Atoll's `atoll` mode, in a container on your computer: `shell@atoll` and
VibeOS's modules from this tree, at the 6T's logical size (360x780), with a remote control. You
drive it with touch, keys and screenshots from the command line, or an agent does it over MCP.
Nothing here touches a phone or your desktop session: the shell, its session bus and its settings
belong to the container.

It has none of the 6T's hardware: no modem, camera, sensors, audio or battery. A change that
depends on the hardware is still measured on the phone.

## Images

| | |
| --- | --- |
| `fedora` | Fedora with GNOME Shell Mobile from the `@mobility/gnome-mobile` COPR, native: fast, and a window if you want one. The default |
| `debian` | Debian sid arm64 with VibeOS's archive, as on the 6T: VibeOS's GNOME Shell Mobile, VibeOS's apps and GNOME's. Runs under qemu-user: slow, but the phone's own packages |

You need podman. For `debian` on an x86 computer you also need qemu-user-static (Fedora:
`sudo dnf install qemu-user-static`).

```sh
atoll/sim/atoll-sim build            # once, and after a change to a Containerfile
atoll/sim/atoll-sim build debian
```

## Use

```sh
atoll/sim/atoll-sim start                     # headless, unlocked; --image debian, --locked, --lang de_DE.UTF-8
atoll/sim/atoll-sim shot /tmp/home.png        # a screenshot
atoll/sim/atoll-sim swipe 180 778 180 350     # up from the bottom edge: the overview
atoll/sim/atoll-sim launch org.gnome.Epiphany # an app, waiting for its window
atoll/sim/atoll-sim tap 180 400
atoll/sim/atoll-sim type 'atoll' && atoll/sim/atoll-sim key Return
atoll/sim/atoll-sim state                     # JSON: mode, lock, overview, size class, windows
atoll/sim/atoll-sim stop
```

`atoll-sim` without arguments lists every command. Coordinates are logical pixels, the
screenshot's pixels at the default scale 1. The shell runs the tree as it is: after a change to
`atoll/shell-atoll/` or `extension/`, `stop` and `start` again.

`start --window` shows the simulator on your desktop too, in a window of mutter's devkit (Fedora
image, a Wayland session). The remote control works the same in a window. In the window the
mouse is a pointer; the devkit's main menu (top right) turns it into a finger with *Emulate
touch*, and sends Super and the other shortcuts to the simulator instead of your desktop with
*Inhibit system shortcuts*. Closing the window ends the simulator. The window is a screen-sharing
session of the simulated shell, so the top bar's stop-sharing button would end it too: the
simulator hides that button. The devkit makes the window at least 480 pixels wide.

`ATOLL_SIM_NAME` runs more than one simulator side by side (`ATOLL_SIM_NAME=deb atoll-sim start
--image debian`). Logs, screenshots and the session's home are in
`~/.local/state/atoll-sim/NAME/`.

## For an agent: MCP

`atoll-sim mcp` is an MCP server on stdio (Python's standard library only), with the commands as
tools; a screenshot comes back as an image. In a client's configuration:

```json
{ "atoll-sim": { "command": "/path/to/atoll/atoll/sim/atoll-sim", "args": ["mcp"] } }
```

The `eval` tool runs JavaScript inside the simulator's shell. It reaches only the container.

## Selftest

```sh
atoll/sim/atoll-sim selftest          # fedora; selftest debian for the other
```

It starts a simulator of its own and checks that `shell@atoll` runs, that the quick settings and
the phone's app grid are complete, that a screenshot has the monitor's size, that an app starts and
gets the keys typed, and that a swipe up from the bottom edge shows the overview.

## How it works

- `shell.sh` is the container's command: a session bus, a stand-in for GDM and
  systemd-hostnamed (a handset) from `atoll/tests/session-mode-gdm.js`, then
  `gnome-shell --mode=atoll` with `control.js` as its automation script.
- `control.js` never returns from the script, so the shell keeps running, and serves
  `org.atoll.Sim` (`iface.js`) on the shell's session bus. Touch, pointer and keys are virtual
  devices of the shell's seat, made at startup: a keyboard made at its first key lost that key.
- `call.js` calls `org.atoll.Sim` inside the container (`podman exec`); `atoll-sim` and `mcp.py`
  go through it.
- `atoll-hide-replaced-apps` runs into the container's `/run/sim/atoll`, the first data
  directory, so the app grid shows Atoll's choice of apps as on the phone.
- Glycin (the shell's PNG encoder) runs without its bubblewrap sandbox, which a rootless container
  cannot give it (`GLYCIN_DISABLE_SANDBOX`).
