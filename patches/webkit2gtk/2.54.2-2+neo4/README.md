# WebKitGTK 2.54.2-2+neo4

The WebKitGTK 6.0 (GTK 4) for VibeOS 0.1.6: Debian's `webkit2gtk` 2.54.2-2 with six patches and a changed
`debian/rules`, cross-built for arm64. It is +neo1 (`../2.54.2-2+neo1`, in the 0.1.5 image) with three patches more.

| Patch | What it does |
| --- | --- |
| `touch-scroll-resample.patch` | GTK: touch scrolling resampled to the frame clock (a 240 Hz touchscreen sent 0-3 scroll steps per frame) |
| `gtk-full-refresh-rate.patch` | GTK: pages render at the display's refresh rate, not near 60 fps |
| `cross-gir-scanner-target.patch` | cross-building with clang: the GObject-introspection scanner is given the target |
| `display-link-panel-refresh.patch` (+neo2) | the display link at the panel's real rate: the KMS connector found by name, rotated panels, the screen off and on, GTK's timer fallback at the monitor's rate |
| `kinetic-fling-android.patch` (+neo3) | touch fling as on Android: OverScroller's spline, VelocityTracker's velocity |
| `display-link-frame-clock.patch` (+neo4) | GTK: the display link ticks on the window's GTK frame clock, not on its own vblank thread |

`series` lists them in order. They go after Debian's own `debian/patches/series`. `debian.diff` is +neo1's (see its
README): GTK 4 flavour only, `-g0`, ARMv8.2 without RCpc, the cross-building fixes.

## Why +neo4

On the Mi Pad 5 (120 Hz) about one shown frame in ten took no step of a scroll or fling, or two. WebKit's display
link (the fling's ticks, requestAnimationFrame, new tiles) ran on a vblank thread of its own, while GTK painted the
page, and released the web process's compositor for its next frame, on GTK's frame clock: two 120 Hz clocks whose
phase drifted. The display link now ticks on the frame clock of the window that shows the page, after GTK's tick
callbacks (the touch scroll's step) and before the paint. When that clock does not tick (the window hidden, the
screen off) the vblank thread or the timer runs as before. `WEBKIT_DISPLAY_LINK_FRAME_CLOCK=0` in the browser's
environment turns it off.

## Base

Debian source package `webkit2gtk` 2.54.2-2 (`webkit2gtk_2.54.2-2.dsc`, sha256
`19e2f727e8a9cf58e3005d6bfba8434dac73cb3fa127c882a1ca60fe2780b3c0`).

## Rebuild

    apt-get source webkit2gtk=2.54.2-2      # or dget the .dsc from snapshot.debian.org
    cd webkit2gtk-2.54.2
    patch -p1 < PATCHES/webkit2gtk/2.54.2-2+neo4/debian.diff
    cp PATCHES/webkit2gtk/2.54.2-2+neo4/*.patch debian/patches/
    cat PATCHES/webkit2gtk/2.54.2-2+neo4/series >> debian/patches/series
    dch -v 2.54.2-2+neo4 -D unstable "VibeOS: see patches/webkit2gtk/2.54.2-2+neo4"
    DEB_BUILD_OPTIONS="nocheck nodoc parallel=8" dpkg-buildpackage -a arm64 -B -d -Pcross,nocheck,nodoc -uc -us

The +neo2, +neo3 and +neo4 builds added their patch to the +neo1 build tree with `quilt push` and rebuilt it with
`dpkg-buildpackage -nc` (only the changed sources), with `debian/debhelper-build-stamp` and the
`debian/*.debhelper.log` files moved aside first: with them dh skips the build and packages the old binaries.

## Licence

The files these patches change or add are BSD-2-Clause (WebKitGTK as a whole is LGPL-2.1-or-later and BSD-2-Clause,
file by file; see Debian's `debian/copyright`). `debian.diff` changes Debian's packaging, which is LGPL-2-or-later.
