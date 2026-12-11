# clocks

GNOME Clocks from the [atoll-os/gnome-clocks](https://github.com/atoll-os/gnome-clocks) fork (GPL-2.0-or-later),
built for Debian sid on arm64 and amd64. The fork is upstream's `51.0` plus the commits in its
`PATCHES.md`: every enabled alarm is handed to VibeOS's `vibeos.Wakeup` service, which wakes a sleeping phone for it;
a logind sleep inhibitor is held while one rings. Without `vibeos.Wakeup` on the system bus Clocks behaves as upstream.

`build.sh` clones the fork at a pinned commit, takes Debian's own `debian/` directory of the same upstream release
(checked against a sha256), adds a changelog entry, builds with `-Dautostart=true` and checks the deb has the XDG
autostart entry. That entry starts `gnome-clocks --gapplication-service` at login: it builds its window hidden only
while `vibeos.Wakeup` is on the bus, so Clocks is running when the phone wakes, and exits after its inactivity timeout
otherwise. The package has Debian's name at Debian's version plus `+atoll1`, so it replaces Debian's own.

The fork's own test (`meson test alarm-wakeup`, a fake `vibeos.Wakeup` and logind on a private bus) is not run by
`build.sh` (`nocheck`).

The clock role in `atoll/session/apps` is switched to this package (`atoll-apps` depends on its version). On the 6T
(Atoll 0.1.9), an alarm set 9 minutes ahead woke the suspended phone on the minute and rang (vibeos-wakeup logged the
wake; the alarm was set through gsettings, not in the app's window).

## Build locally

```sh
podman run --rm -v "$PWD":/src:Z debian:sid sh /src/atoll/clocks/build.sh /src/out
```

## Release

Tag `pkg/atoll-clocks/<version>` (`VERSION` in `build.sh`) publishes the deb, `SHA256SUMS` and the source tarball as a
GitHub release.
