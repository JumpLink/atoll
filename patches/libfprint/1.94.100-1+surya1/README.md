# libfprint 1:1.94.100-1+surya1

Replaced by [+surya2](../1.94.100-1+surya2/) before it shipped: with 0018, the first open after fprintd's start sent
INIT to a sensor powered up again with no reset handed to the TA, so the first claim after each start saw no finger
IRQ. +surya2's 0019 brings the TA up at the probe instead.

libfprint for the POCO X3 NFC's Goodix side sensor: upstream libfprint 1.94.100 with Debian's 1:1.94.10-1 packaging
and eighteen patches, which add the `goodixqsee` driver (a match-on-chip sensor driven through a QSEECOM trusted app,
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

`series` lists them in order; they are the source package's `debian/patches` (and `debian/patches/series`).
`debian.diff` is the rest of the change to Debian's `debian/`: the changelog entry and a `debian/copyright` stanza for
the driver's files.

## Base

- Upstream: libfprint 1.94.100, `80a4b5ec612892c5c056c48dddaa561452cf37ec` ("build: Release libfprint 1.94.100").
  `libfprint_1.94.100.orig.tar.xz` is `git archive --prefix=libfprint-1.94.100/` of it, xz -6 (sha256
  `8ae0b27b7e3db7ad866c07720a627222dc9d1739ba70bcf3c01d7f0515bf2c15`).
- The patches: RedLicorice's fork (github.com/RedLicorice/libfprint, branch `surya-fp`), which carries Dawid
  Wróbel's driver; the last three are VibeOS's.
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
    cp PATCHES/libfprint/1.94.100-1+surya1/*.patch PATCHES/libfprint/1.94.100-1+surya1/series libfprint-1.94.100/debian/patches/
    cd libfprint-1.94.100 && patch -p1 < PATCHES/libfprint/1.94.100-1+surya1/debian.diff
    dpkg-buildpackage -us -uc -F           # arm64, Debian sid

## Shipped in

Not in an image or the archive yet (built for VibeOS 0.1.9 on the POCO X3 NFC). The archive's
`vibeos-builds.pref` pins `+suryaN` builds of libfprint over Debian's, whose libfprint has no such driver.

## Licence

LGPL-2.1-or-later, as libfprint; the driver's files say so in `debian/copyright`.

## How this set was checked

- The patches are `git format-patch 80a4b5e..81d05d0` of the `surya-fp` branch; applied in order to the orig tarball
  they give that branch's tree byte for byte (`diff -r` against `git archive 81d05d0`).
- Built on arm64 (Debian sid chroot, qemu-user), `dpkg-buildpackage -F`: dpkg-source applied 0001 to 0018, the test
  suite passed (130 of 130, `goodix-qsee-proto` among them; none skipped), and `dpkg-gensymbols` at check level 2
  (Debian's `debian/rules`) found the symbols file exact. `libfprint-2-2` depends on libc6 (>= 2.38),
  libglib2.0-0t64 (>= 2.68.0), libgudev-1.0-0 (>= 146), libgusb2a (>= 0.3.3), libpixman-1-0 (>= 0.30.0) and
  libssl3t64 (>= 3.0.0), all below the 0.1.8 image's versions. That build ran with the three VibeOS patches as first
  exported (another author and date in their mail headers, the same bodies: `diff` of the two `debian.tar.xz` shows
  only the From/Date lines); the source package was then made again with `dpkg-source -b` from these files
  (`libfprint_1.94.100-1+surya1.dsc` sha256 `2b868d76e57c7c65505977b34c9062509d43ba601e7ceb40ee4447ddd9e47105`), so
  the patched tree, and so the binaries, are the same.
- On the VibeOS 0.1.8 POCO X3 NFC root (the system image, the POCO payload, its first boot), with fprintd,
  libpam-fprintd, qsee-supplicant and `vibeos-fingerprint-qsee`: offline, only these five installed, nothing else
  changed, `apt-get check`, `dpkg --audit` and `dpkg --verify` clean, every "=" dependency of the root holding.
- On a POCO X3 NFC (Goodix sensor): the probe loads the TA and DETECT_SENSOR answers (one device, 27 enrol stages),
  the enrolment made with the test stack is listed, Claim / VerifyStart("any") / VerifyStop / Release are clean on
  the system bus, `/dev/goodix_fp` is open and its IRQ requested only while a claim holds it, and the second claim's
  power-up reset is handed to the TA ("power-up handled in 446 ms: TA took the sensor reset").
