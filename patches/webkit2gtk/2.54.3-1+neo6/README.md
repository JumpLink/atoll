# WebKitGTK 2.54.3-1+neo6

The WebKitGTK 6.0 (GTK 4) for VibeOS: Debian's `webkit2gtk` 2.54.3-1 with eight patches and a changed
`debian/rules`, cross-built for arm64. It is 2.54.2-2+neo6 (`../2.54.2-2+neo6`) moved to Debian's 2.54.3-1, so that
the pin that keeps VibeOS's build (`archive/vibeos-builds.pref`) does not keep phones below Debian's own WebKitGTK.
The patches do what they did on 2.54.2; see that folder's README for each one and for why +neo5 and +neo6.

| Patch | What it does |
| --- | --- |
| `touch-scroll-resample.patch` | GTK: touch scrolling resampled to the frame clock (a 240 Hz touchscreen sent 0-3 scroll steps per frame) |
| `gtk-full-refresh-rate.patch` | GTK: pages render at the display's refresh rate, not near 60 fps |
| `cross-gir-scanner-target.patch` | cross-building with clang: the GObject-introspection scanner is given the target |
| `display-link-panel-refresh.patch` | the display link at the panel's real rate: the KMS connector found by name, rotated panels, the screen off and on, GTK's timer fallback at the monitor's rate |
| `kinetic-fling-android.patch` | touch fling as on Android: OverScroller's spline, VelocityTracker's velocity |
| `display-link-frame-clock.patch` | GTK: the display link ticks on the window's GTK frame clock, not on its own vblank thread |
| `gtk-dmabuf-release-on-texture-destroy.patch` | GTK: a DMA-BUF buffer goes back to the web process only once GTK has dropped every texture built on it |
| `gtk-dmabuf-release-never-waits-forever.patch` | GTK: that release never waits forever, and the web process holds at most 6 buffers |

`series` lists them in order. They go after Debian's own `debian/patches/series`.

## From 2.54.2-2 to 2.54.3-1

The eight were moved with a three-way merge (Debian 2.54.2-2 with Debian's patches, the eight on top, onto Debian
2.54.3-1 with Debian's patches). In 14 of the 16 files they touch, the lines they add and remove are the same as on
2.54.2. The other two:

- `Source/cmake/FindGI.cmake` (`cross-gir-scanner-target.patch`): 2.54.3 passes the scanner its environment as a
  list (`scanner_env`, with the sanitizer flags when they are on). The target goes into `CC` there, in both cases.
- `Source/WebKit/UIProcess/gtk/DisplayVBlankMonitorDRM.cpp` (`display-link-panel-refresh.patch`): 2.54.3 finds the
  KMS connector by its name itself. The patch keeps its own lookup, which also matches a turned panel by its size,
  tells a screen that is off, and reads the CRTC's refresh rate; the file is 2.54.2-2+neo6's plus 2.54.3's four new
  includes.

`WebKitWebViewBase.cpp` keeps 2.54.3's new synthetic-tap state next to the patch's touch-scroll state. 2.54.3's other
changes to the files the patches touch (buffer ids as `RendererBufferIdentifier`, the release-unused-buffers timer
made only when the page is hidden) are outside the patches' code: the web process's buffer cap and the UI process's
release are line for line +neo6's.

`debian.diff` is 2.54.2-2+neo6's without its third part: Debian's 2.54.3-1 turns the bubblewrap sandbox on by
architecture, so the cross-build fix for its `pkg-config` check has nothing left to fix. The other three parts (GTK 4
flavour only, `-g0`, ARMv8.2 without RCpc, the cross-building fixes) are unchanged, made against 2.54.3-1's
`debian/rules`.

## Base

Debian source package `webkit2gtk` 2.54.3-1 (`webkit2gtk_2.54.3-1.dsc`, sha256
`8db07a9f74edadafad91eb4093b4f7e31e6a778b4438ce26c3871761b6bd1f61`).

## Checked against the build

The 2.54.3-1+neo6 binaries were built (2026-11-30, a clean cross build of the whole tree) from a tree whose
`debian/patches/series` is Debian's followed by this `series`, each patch's diff byte for byte the one here (the
second note in `cross-gir-scanner-target.patch`'s header was written while it built), and whose `debian/rules`
differs from Debian's 2.54.3-1 by exactly `debian.diff`. Its packages (sha256):

    7e5d6d7eab459ad4b62e2ebc32573858afda20f5e754a83dacf71b10ab258ce8  libjavascriptcoregtk-6.0-1_2.54.3-1+neo6_arm64.deb
    c31d1d206b1e23d3ab5049037fb8b9327b97609fb12dcf74029d0823c710c976  libwebkitgtk-6.0-4_2.54.3-1+neo6_arm64.deb
    7bfa4fedb8d57dfacf052532108f864621ae8b76183671814848c0a90fbf58d9  gir1.2-javascriptcoregtk-6.0_2.54.3-1+neo6_arm64.deb
    449ffb6f2b3253ab39cc63bf2559e1d263b8b202ea4ce4ce09ea8db33e42b9e7  gir1.2-webkit-6.0_2.54.3-1+neo6_arm64.deb
    ab1594226f0bc1b386ab8b60093597093dcb75cf6ecbe61d54660d7021c485c2  libjavascriptcoregtk-6.0-dev_2.54.3-1+neo6_arm64.deb
    f11c540b758fb8cce4ccff7c5ebf1e5883c78d61210505d7914907cbe0a0a385  libwebkitgtk-6.0-dev_2.54.3-1+neo6_arm64.deb

- `libwebkitgtk-6.0-4` still depends on `bubblewrap` and `xdg-dbus-proxy`: the sandbox is on, now by Debian's own
  list of architectures. Its library holds the never-waits-forever patch's message (`AcceleratedSurface: no buffer
  given back by the UI process`).
- Its Depends against 2.54.2-2+neo6's: `libflite1` is gone and `libmanette-0.2-0` asks for 0.2.9. Neither is a
  patch's doing: 2.54.3 opens Flite with `dlopen()` the first time a page uses speech synthesis
  (`Source/WebCore/platform/gstreamer/WebKitFliteSourceGStreamer.cpp`), so pages have speech synthesis only where
  `libflite1` is installed. `libjavascriptcoregtk-6.0-1`'s Depends are 2.54.2-2+neo6's.
- The buffer policy (at most 6 buffers in the web process; a release still waiting two swaps and 50 ms later is
  done anyway) is +neo6's line for line. A model of it (the policy alone in a headless weston, with VibeOS's GTK
  4.24.1 and Mesa) ran 3600 frames with offload on, off and refused, with and without damage: flat at 3 or 4 buffers
  (5 with a compositor that holds each buffer 200 ms), never a forced reuse, where +neo5 leaked one buffer a frame.
  The capture on a phone that +neo6's README reports for 2.54.2-2+neo6 has not been made for this build.

## Rebuild

    apt-get source webkit2gtk=2.54.3-1      # or dget the .dsc from snapshot.debian.org
    cd webkit2gtk-2.54.3
    patch -p1 < PATCHES/webkit2gtk/2.54.3-1+neo6/debian.diff
    cp PATCHES/webkit2gtk/2.54.3-1+neo6/*.patch debian/patches/
    cat PATCHES/webkit2gtk/2.54.3-1+neo6/series >> debian/patches/series
    dch -v 2.54.3-1+neo6 -D unstable "VibeOS: see patches/webkit2gtk/2.54.3-1+neo6"
    DEB_BUILD_OPTIONS="nocheck nodoc parallel=6" dpkg-buildpackage -a arm64 -B -d -Pcross,nocheck,nodoc -uc -us

## Licence

The files these patches change or add are BSD-2-Clause (WebKitGTK as a whole is LGPL-2.1-or-later and BSD-2-Clause,
file by file; see Debian's `debian/copyright`). `debian.diff` changes Debian's packaging, which is LGPL-2-or-later.
