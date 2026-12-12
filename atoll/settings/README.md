# settings

GNOME Settings from the [atoll-os/gnome-control-center](https://github.com/atoll-os/gnome-control-center) fork
(GPL-2.0-or-later), built for Debian sid on arm64 and amd64. The fork is upstream's `51.1` plus the commits in its
`PATCHES.md`: the Users panel's password dialog changes the user's own lock-screen PIN or password through Atoll's
`atoll-set-own-password` (via pkexec) and `atoll-keyring-rekey` (`atoll/password/`) instead of `passwd`, which refuses a
four-digit PIN. It accepts a PIN of 4 to 12 digits, keeps pwquality's rules for passwords and shows the helpers' errors in
the dialog. Without `/usr/libexec/atoll-set-own-password` the dialog behaves as upstream.

`build.sh` clones the fork at a pinned commit, adds upstream's `gvc` and `libgxdp` subprojects at the commits 51.1 pins (a git archive of
the fork has no submodules), takes Debian's own `debian/` directory of the same upstream release (checked against a
sha256) and applies its patches to the tree, adds a changelog entry and builds Debian's packages. The packages have
Debian's names at Debian's version plus `+atollN`, so they replace Debian's own. The git tag and the file names leave out
Debian's epoch (`1:`), because a tag cannot hold a colon.

The fork's own test (`meson test test-atoll-password`, fake `pkexec`, helper and keyring helper) is not run by `build.sh`
(`nocheck`); upstream's `test-keyboard` fails in a bare container (no `en_US.UTF-8` locale).

Not wired in yet: the settings role in `atoll/session/apps` still names the Settings of VibeOS, and no `atoll-apps`
dependency points here. That waits for a measurement on the phone.

## Build locally

```sh
podman run --rm -v "$PWD":/src:Z debian:sid sh /src/atoll/settings/build.sh /src/out
```

## Release

Tag `pkg/atoll-settings/<version>` (`VERSION` in `build.sh`) publishes the debs, `SHA256SUMS` and the source tarball as a
GitHub release.
