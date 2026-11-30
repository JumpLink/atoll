# WebKitGTK 2.54.2-2+neo6

The WebKitGTK 6.0 (GTK 4) for VibeOS 0.1.7: Debian's `webkit2gtk` 2.54.2-2 with eight patches and a changed
`debian/rules`, cross-built for arm64. It is +neo4 (`../2.54.2-2+neo4`) with two patches more, which the Browser's
GtkGraphicsOffload (VibeOS 0.1.7) needs: without them images step back a few pixels while a page scrolls.

| Patch | What it does |
| --- | --- |
| `touch-scroll-resample.patch` | GTK: touch scrolling resampled to the frame clock (a 240 Hz touchscreen sent 0-3 scroll steps per frame) |
| `gtk-full-refresh-rate.patch` | GTK: pages render at the display's refresh rate, not near 60 fps |
| `cross-gir-scanner-target.patch` | cross-building with clang: the GObject-introspection scanner is given the target |
| `display-link-panel-refresh.patch` (+neo2) | the display link at the panel's real rate: the KMS connector found by name, rotated panels, the screen off and on, GTK's timer fallback at the monitor's rate |
| `kinetic-fling-android.patch` (+neo3) | touch fling as on Android: OverScroller's spline, VelocityTracker's velocity |
| `display-link-frame-clock.patch` (+neo4) | GTK: the display link ticks on the window's GTK frame clock, not on its own vblank thread |
| `gtk-dmabuf-release-on-texture-destroy.patch` (+neo5) | GTK: a DMA-BUF buffer goes back to the web process only once GTK has dropped every texture built on it |
| `gtk-dmabuf-release-never-waits-forever.patch` (+neo6) | GTK: that release never waits forever, and the web process holds at most 6 buffers |

`series` lists them in order. They go after Debian's own `debian/patches/series`. `debian.diff` is +neo1's and
+neo4's, unchanged (see `../2.54.2-2+neo4/README.md`): GTK 4 flavour only, `-g0`, ARMv8.2 without RCpc, the
cross-building fixes.

## Why +neo5 and +neo6

With GtkGraphicsOffload the compositor shows the web process's DMA-BUF itself, and GTK keeps the texture built on it
until the compositor releases the Wayland buffer. WebKit gave the previous buffer back to the web process as soon as
the next one was snapshotted, so the web process drew the frame after next into the buffer still on screen: the
compositor showed frame N+2 before N+1 (images and animations stepping back while text scrolled smoothly) or tore.

+neo5 gave a buffer back only when every texture built on it was destroyed. When GTK composites the texture itself
(offload off or refused) that destroy never came, and the web process allocated a new buffer for every frame until
the GPU allocator ran out and the view went black. **+neo5 never shipped.**

+neo6 keeps +neo5's release and makes it unable to wait forever: the texture builder no longer holds the previous
frame's texture, a release still waiting two swaps and 50 ms later is done anyway, and the web process holds at most
6 buffers, past which it reuses its oldest (logged at most every 10 s, with a count). On the Galaxy S10e (2026-11-30,
a 30 s capture of a scrolled page) the web process used 4 buffers over 1177 frames, with no growth.

## Base

Debian source package `webkit2gtk` 2.54.2-2 (`webkit2gtk_2.54.2-2.dsc`, sha256
`19e2f727e8a9cf58e3005d6bfba8434dac73cb3fa127c882a1ca60fe2780b3c0`).

## Checked against the build

The 2.54.2-2+neo6 binaries were built from a tree whose `debian/patches/series` is Debian's followed by this
`series`, each patch byte for byte the one here, and whose `debian/rules` differs from Debian's 2.54.2-2 by exactly
`debian.diff`. Its packages (sha256):

    c53dec299a976c1046479463ff2c2437b292c0e41542e9c7f1b7e441de5005ee  libjavascriptcoregtk-6.0-1_2.54.2-2+neo6_arm64.deb
    6486c67bce641c09c7cfea85d613144eb804e326387821b893d8830be78476ce  libwebkitgtk-6.0-4_2.54.2-2+neo6_arm64.deb
    5b5d8668335745689f7800ce459f12436df9be8fcd97eab799624493a1e7ed90  gir1.2-javascriptcoregtk-6.0_2.54.2-2+neo6_arm64.deb
    2333f2486f2a06031a06ef19420546b3fce1a4233c5629f35ce3c7e6442383e6  gir1.2-webkit-6.0_2.54.2-2+neo6_arm64.deb
    b2ee02c8af150bf85620f827fd1548a597c63af292ba90cae3ed02a384bc06b9  libjavascriptcoregtk-6.0-dev_2.54.2-2+neo6_arm64.deb
    dad16b5085b957917fdce64ad608925075d92762b82193a229e754b2b158ef7b  libwebkitgtk-6.0-dev_2.54.2-2+neo6_arm64.deb

## Rebuild

    apt-get source webkit2gtk=2.54.2-2      # or dget the .dsc from snapshot.debian.org
    cd webkit2gtk-2.54.2
    patch -p1 < PATCHES/webkit2gtk/2.54.2-2+neo6/debian.diff
    cp PATCHES/webkit2gtk/2.54.2-2+neo6/*.patch debian/patches/
    cat PATCHES/webkit2gtk/2.54.2-2+neo6/series >> debian/patches/series
    dch -v 2.54.2-2+neo6 -D unstable "VibeOS: see patches/webkit2gtk/2.54.2-2+neo6"
    DEB_BUILD_OPTIONS="nocheck nodoc parallel=8" dpkg-buildpackage -a arm64 -B -d -Pcross,nocheck,nodoc -uc -us

The +neo5 and +neo6 builds, like +neo2 to +neo4, added their patch to the earlier build tree with `quilt push` and
rebuilt it with `dpkg-buildpackage -nc` (only the changed sources), with `debian/debhelper-build-stamp` and the
`debian/*.debhelper.log` files moved aside first: with them dh skips the build and packages the old binaries.

## Licence

The files these patches change or add are BSD-2-Clause (WebKitGTK as a whole is LGPL-2.1-or-later and BSD-2-Clause,
file by file; see Debian's `debian/copyright`). `debian.diff` changes Debian's packaging, which is LGPL-2-or-later.
