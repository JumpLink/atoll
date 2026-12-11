<p align="center"><img src="atoll/branding/atoll-logo.svg" width="96" alt="Atoll logo"></p>
<h1 align="center">Atoll</h1>

**Atoll is a phone OS on Debian and GNOME.** It runs GNOME Shell Mobile, in Atoll's own fork, and GNOME's apps.
Its aim is a phone running Linux that you can use every day. For that Atoll works where a phone falls short today:
touch in the shell and in the apps, the device's kernel and drivers, and the services behind calls, alarms and the
camera. Changes are written so they can go upstream.

The first device is the **OnePlus 6T** (`fajita`) on mainline Linux. Atoll is early work: expect rough edges.

## What it is made of

| Part | Where | What |
|---|---|---|
| GNOME Shell Mobile | [atoll-os/gnome-shell-mobile](https://github.com/atoll-os/gnome-shell-mobile), built by [`atoll/mobile-shell`](atoll/mobile-shell/README.md) | upstream gnome-shell-mobile and mutter-mobile with Atoll's patches as topic branches, packaged as `atoll-mobile-shell` in `/opt/gnome-mobile` |
| Shell extension | [`atoll/shell-atoll`](atoll/shell-atoll) | `gnome-shell-extension-atoll`: phone functions on top of GNOME Mobile's own UI |
| Session | [`atoll/session`](atoll/session) | `atoll-session`: GNOME's session with the mobile shell in its `atoll` mode, and which app fills which role |
| Apps | `atoll-apps`, [atoll-os/gnome-clocks](https://github.com/atoll-os/gnome-clocks) | GNOME's apps, and forks of them where a phone needs more |
| Priel | [atoll-os/priel](https://github.com/atoll-os/priel) | touch-first Adwaita widgets on GTK 4 and libadwaita, for GNOME apps you use with your fingers |
| Kernel | [atoll-os/linux-fajita](https://github.com/atoll-os/linux-fajita) | mainline Linux for the OnePlus 6T, based on sdm845-mainline |
| Patched Debian packages | [`atoll/patched-packages`](atoll/patched-packages) | Atoll's builds of libcamera and NetworkManager, pinned over Debian's |
| Archive | [atoll-os/atoll-archive](https://github.com/atoll-os/atoll-archive) | the signed apt archive |
| Image | [`atoll/image`](atoll/image) | the phone's system image |

A fork of a GNOME app is a patch series on the upstream release, listed in the fork's `PATCHES.md`, so each change
stays visible and can be offered upstream.

## The shell

GNOME Mobile keeps its own UI: Adwaita, its lock screen, its quick settings and its app grid. Atoll's extension
(`shell@atoll`) adds what a phone needs on top:

- the quick settings pull down from the top edge with a finger;
- a flashlight tile in the quick settings;
- a Stay Awake tile that keeps the phone out of suspend, and shows when an app already does;
- word suggestions in the strip of GNOME's on-screen keyboard;
- a button to rotate the screen while auto-rotate is off;
- Restart to Bootloader and Switch Session in the power menu.

More phone functions come from modules of VibeOS's shell extension, which `shell@atoll` imports unchanged: among
them the display cutout, haptics on the keyboard's keys and the system sounds. Atoll replaces them one by one.

## The apps

[`atoll/session/apps`](atoll/session/apps) lists each role and its app. A role switches to GNOME's app once that app
reads the same data and nothing is lost on the way.

| Role | App |
|---|---|
| Web | GNOME Web; Firefox ESR with postmarketOS's mobile configuration |
| Software | GNOME Software |
| Files | Files (Nautilus) |
| Terminal | Console |
| Calculator, Weather | GNOME Calculator, GNOME Weather |
| Contacts, Calendar | GNOME Contacts, GNOME Calendar (evolution-data-server) |
| Camera | Snapshot |

Still to switch: calls and messages, the clock (Atoll's GNOME Clocks fork, whose alarms wake a sleeping phone),
maps, and Settings.

## Install

Atoll's packages are in its signed apt archive; [atoll-os/atoll-archive](https://github.com/atoll-os/atoll-archive)
says how to add it. Each release here carries the same `.deb` files with their `SHA256SUMS`. There is no
ready-made phone image to download yet.

## Build from source

The packages, in a Debian sid environment with the build dependencies of `atoll/debian/control`:

```sh
cd atoll
dpkg-buildpackage -us -uc -b
```

The mobile shell builds in a `debian:sid` container:

```sh
podman run --rm -v "$PWD":/src:Z debian:sid sh /src/atoll/mobile-shell/build.sh /src/out
```

The tests are the `atoll/tests/*.sh` scripts, which CI runs on every pull request.
[`atoll/sim`](atoll/sim/README.md) runs Atoll's session in a container on your computer, without a phone.

## Where it comes from

Atoll began as a fork of [VibeOS](https://github.com/pulpoff/vibeos). The directories at the top of this tree
(`apps/`, `extension/`, `image/`, `debian/` and the rest) are VibeOS's code; Atoll's own is under [`atoll/`](atoll).
Atoll takes over what is useful there, in GNOME's design, and replaces the rest with GNOME's own parts.

## License

Atoll's code under `atoll/` and VibeOS's code are under the [MIT license](LICENSE). The patches and forks are under the
licences of what they change. [`debian/copyright`](debian/copyright) and
[`atoll/debian/copyright`](atoll/debian/copyright) list every file.
