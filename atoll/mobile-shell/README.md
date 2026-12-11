# atoll-mobile-shell

Atoll's own build of GNOME Shell Mobile (the mobile shell project's `mutter-mobile` and
`gnome-shell-mobile`, installed in `/opt/gnome-mobile`). It replaces VibeOS's `vibeos-mobile-shell`
(`Provides` it at its own version, so VibeOS's `Recommends: vibeos-mobile-shell (>= …)` holds;
`Conflicts` and `Replaces` it), so the shell's source, its patches and its build are
Atoll's own and no longer a binary taken over.

`build.sh` pins both sources by commit (and checks them), builds mutter, then the shell against it,
sets the RUNPATHs that keep the tree's `libmutter-51.so.0` apart from Debian's of the same soname,
and packs the `.deb`. It also writes the two source tarballs (`git archive` of each commit and of
its subprojects, plus the patch series) that the GPL asks to be published with the binaries.

## Build locally

`build.sh` runs as root in a `debian:sid` container, for that container's architecture (arm64 on an
arm64 host, amd64 otherwise):

```sh
podman run --rm -v "$PWD":/src:Z debian:sid sh /src/atoll/mobile-shell/build.sh /src/out
```

`out/` gets `atoll-mobile-shell_<version>_<arch>.deb` and the `mutter-mobile_*` and
`gnome-shell-mobile_*` source tarballs. The mutter devkit (the simulator's window) is built on amd64
only.

## Changing the shell

- The shell's changes live as topic branches in
  [atoll-os/gnome-shell-mobile](https://github.com/atoll-os/gnome-shell-mobile); `SHELL_URL` and
  `SHELL_COMMIT` at the top of `build.sh` name the commit that is built.
- Changes to mutter are a series in `patches/mutter/series` (one patch file name per line, files
  beside it). The nine there are VibeOS's `patches/mutter` 0001-0009, each with its author, all of
  which apply to mutter-mobile 51.2.mobile.8 unchanged. `atoll/tests/mutter-close.sh` checks 0009
  (a window closing crashed the shell) against that source, and fails without it.
- The shell carries VibeOS's `patches/gnome-shell` 0002-0009 as commits on `atoll-51`; 0001 is
  dropped, as upstream solved it its own way (the fork's `PATCHES.md` says how).
- A new version: change `TAG`, the commits and `VERSION` in `build.sh`, and push the tag
  `pkg/atoll-mobile-shell/<VERSION>`; the workflow `.github/workflows/mobile-shell.yml` publishes
  the debs and tarballs as that tag's GitHub release.

## Replacing vibeos-mobile-shell on a phone

Both packages are `Protected: yes`, so apt removes VibeOS's only when told to: named with a minus
(`apt-get install --allow-remove-essential ./atoll-mobile-shell_….deb vibeos-mobile-shell-`). Without
the name, apt 3's solver keeps the installed one and refuses the install (CI, 2026-12-11). That switch is a phone step of its own (roadmap G.6), with a way back
over SSH; the image (system.sh) and the simulator carry `atoll-mobile-shell` from the start; a phone keeps VibeOS's until that step.
