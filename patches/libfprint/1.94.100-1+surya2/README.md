# libfprint 1:1.94.100-1+surya2

libfprint for the POCO X3 NFC's Goodix side sensor: upstream libfprint 1.94.100 with Debian's 1:1.94.10-1 packaging
and nineteen patches, which add the `goodixqsee` driver (a match-on-chip sensor driven through a QSEECOM trusted app,
"TA", in TrustZone: the kernel's Goodix node `/dev/goodix_fp` powers it and raises its interrupt, the TA does
everything else over `/dev/tee*`). Only `libfprint-2-2` goes onto a phone; `vibeos-fingerprint-qsee`
([tools/vibeos-fingerprint-qsee](../../../tools/vibeos-fingerprint-qsee/build-deb.sh)) depends on it.

| Patch | Author | What it does |
| --- | --- | --- |
| `0001-elanmoc-Add-new-PID-0xCB6.patch` | Ken | a USB ID for the elanmoc driver, on the fork's branch below the driver (2026-07-28, after the release) |
| `0002-core-discover-firmware-described-misc-devices.patch` | Dawid Wróbel | a device-tree-described misc device (`goodix,gf316m`, `/dev/goodix_fp`) as a udev device for a driver |
| `0003-tests-fix-dictionary-iteration-without-introspection.patch` | Dawid Wróbel | tests |
| `0004-drivers-add-Goodix-QSEE-match-on-chip-support.patch` | Dawid Wróbel | the `goodixqsee` driver: TA transport, IRQ/netlink, enrol, identify, list, delete |
| `0005`, `0007` | Dawid Wróbel | its documentation (fprintd's device policy, GDM) |
| `0006-goodixqsee-re-arm-every-IRQ-drain-invocation.patch` | Dawid Wróbel | |
| `0008-goodixqsee-handle-trusted-application-exceptions.patch` | Dawid Wróbel | |
| `0009-goodixqsee-add-the-Milan-goodixfp-GF_CHIP_316M-proto.patch` | RedLicorice | the profile of the POCO X3 NFC's TA, `goodixfp` (GF_CHIP_316M, Milan family) |
| `0010` to `0015` | RedLicorice | an identify on an empty gallery, queued IRQ events, Milan's 26 enrol samples, EXIT on close, one TA load per process (a load per claim wedged TrustZone after about thirty in one boot) |
| `0016-goodixqsee-power-the-sensor-down-between-claims-the-.patch` | VibeOS | the sensor is powered only while a claim holds it (`GOODIX_QSEE_IDLE_POWER=on`: powered while fprintd runs); the TA stays loaded and initialised |
| `0017-goodixqsee-hand-the-sensor-s-reset-to-the-TA-after-a.patch` | VibeOS | after a power-up the sensor's reset goes to the TA (CMD 1016), which configures the chip again; an identify waits until a finger or a cancel |
| `0018-goodixqsee-ask-the-TA-for-the-sensor-at-probe-no-dev.patch` | VibeOS | the probe loads the TA and asks for the sensor (DETECT_SENSOR): a POCO built with the FPC sensor instead gets no device |
| `0019-goodixqsee-bring-the-TA-up-at-probe-every-open-the-f.patch` | VibeOS | the probe brings the TA up (INIT, INIT_FINISHED, GET_DEV_INFO after DETECT_SENSOR) and powers the sensor down, so every open, the first after fprintd's start too, hands the sensor's power-up reset to the TA. With 0018 alone the first open sent INIT to a sensor powered up again with no reset handed over: the chip stayed unconfigured, and the first claim after each fprintd start saw no finger IRQ (+surya1, 2026-12-07) |

`series` lists them in order; they are the source package's `debian/patches` (and `debian/patches/series`).
`debian.diff` is the rest of the change to Debian's `debian/`: the changelog entry and a `debian/copyright` stanza for
the driver's files.

## Base

- Upstream: libfprint 1.94.100, `80a4b5ec612892c5c056c48dddaa561452cf37ec` ("build: Release libfprint 1.94.100").
  `libfprint_1.94.100.orig.tar.xz` is `git archive --prefix=libfprint-1.94.100/` of it, xz -6 (sha256
  `8ae0b27b7e3db7ad866c07720a627222dc9d1739ba70bcf3c01d7f0515bf2c15`).
- The patches: RedLicorice's fork (github.com/RedLicorice/libfprint, branch `surya-fp`), which carries Dawid
  Wróbel's driver; the last four are VibeOS's.
- Packaging: Debian's `libfprint` 1:1.94.10-1 `debian/` (`libfprint_1.94.10-1.dsc`, sha256
  `156cf1c7fbfb7f23b814808fe1aaf5955378a4134ca36634a7edbc890edc8f50`; it has no `debian/patches`), unchanged but
  for `debian/patches` and `debian.diff`. Its symbols file needed no change (no symbol added or gone).
  Its udev trigger list (`libfprint-2-2.postinst`) is still 1.94.10's; it names USB readers only.

## Rebuild

    git clone https://gitlab.freedesktop.org/libfprint/libfprint.git && cd libfprint
    git archive --format=tar --prefix=libfprint-1.94.100/ 80a4b5ec612892c5c056c48dddaa561452cf37ec | xz -6 > ../libfprint_1.94.100.orig.tar.xz
    cd .. && tar -xf libfprint_1.94.100.orig.tar.xz
    apt-get source --download-only libfprint=1:1.94.10-1 && dpkg-source -x libfprint_1.94.10-1.dsc
    cp -a libfprint-1.94.10/debian libfprint-1.94.100/ && mkdir -p libfprint-1.94.100/debian/patches
    cp PATCHES/libfprint/1.94.100-1+surya2/*.patch PATCHES/libfprint/1.94.100-1+surya2/series libfprint-1.94.100/debian/patches/
    cd libfprint-1.94.100 && patch -p1 < PATCHES/libfprint/1.94.100-1+surya2/debian.diff
    dpkg-buildpackage -us -uc -F           # arm64, Debian sid

## Shipped in

The archive's system component from VibeOS 1:0.1.8+2 (`libfprint-2-2` alone), with `vibeos-fingerprint-qsee`
1:0.1.8+2, which depends on this build and carries the pin that keeps `+suryaN` builds of libfprint over Debian's, whose
libfprint has no such driver (`/etc/apt/preferences.d/vibeos-fingerprint-qsee.pref`, until vibeos-archive-keyring's
`vibeos-builds.pref` takes it at its next release). Nothing installs them on a phone that does not have them: the POCO
X3 NFC gets them from its device zip. Not in an image yet.

## Licence

LGPL-2.1-or-later, as libfprint; the driver's files say so in `debian/copyright`.

## How this set was checked

- The patches are `git format-patch 80a4b5e..f090b8b` of the `surya-fp` branch; applied in order to the orig tarball
  they give that branch's tree byte for byte (`diff -r` against `git archive f090b8b`), and they are the source
  package's `debian/patches` byte for byte.
- Built on arm64 (Debian sid chroot, qemu-user), `dpkg-buildpackage -F`: dpkg-source applied 0001 to 0019, the test
  suite passed (130 of 130, `goodix-qsee-proto` among them; none skipped), and `dpkg-gensymbols` at check level 2
  found the symbols file exact (`libfprint_1.94.100-1+surya2.dsc` sha256
  `3e6ee15b4c920c351d6d0ef662022320f6f9e63946cc143d4eae23fa795749b4`). `libfprint-2-2`'s dependencies are
  +surya1's.
- On the VibeOS 0.1.8 POCO X3 NFC root (the system image, the POCO payload), with fprintd, libpam-fprintd,
  qsee-supplicant and `vibeos-fingerprint-qsee` 1:0.1.9~fp2, both ways they reach a phone: in the device zip's
  `debs/`, installed by the first boot (`vibeos-device-setup`), and with `dpkg -i` on a root that has had its first
  boot. Offline, only these five installed, nothing else changed, `apt-get check`, `dpkg --audit` and `dpkg --verify`
  clean, every "=" dependency of the root holding.
- 0019's path cannot run on the desk: it needs the sensor and the TA. On a POCO X3 NFC with +surya1 the first claim
  after fprintd's start got no finger IRQ (two IRQs since boot, the owner's touches ignored, 2026-12-07 19:22), and
  every later claim, through the re-power path that 0019 now uses for the first one too, took the reset ("power-up
  handled in 226 ms: TA took the sensor reset") and enrolled or matched.
