Atoll @VERSION@ for the OnePlus 6T (fajita). A pre-release: **not yet tried on a 6T**.

Read `INSTALL-fajita.txt` (attached) before anything else. It says what is erased, what is kept, how to try the boot
image without writing the boot partition, and how to go back. Installing the system zip erases the phone's internal
storage.

On the first start the lock screen asks for a PIN of your own before anything else; until you choose it, the
account has VibeOS's published default password.

## What is in it

- `atoll-@VERSION@-system.zip`: Atoll's system image (VibeOS's generic arm64 system image with Atoll's shell and
  session; `atoll` is the default session) as a LineageOS recovery zip.
- `atoll-@VERSION@-device-fajita.zip`: the 6T's device layer (kernel, modules, firmware, the phone's settings, the
  +fajita builds of libcamera, ModemManager and NetworkManager), made by VibeOS's `nura-to-vibeos`.
- `atoll-@VERSION@-device-fajita-boot.img`: the same boot image for `fastboot boot`, which writes nothing.
- `SHA256SUMS`, `INSTALL-fajita.txt`.

@SPLIT@

## Inputs

The system image (`inputs.txt` of the build):

```
@SYSTEM_INPUTS@
```

The device zip:

```
@DEVICE_INPUTS@
```

Checksums of the assets:

```
@SHA256SUMS@
```

## Measured on the 6T

Nothing yet. Fill in before this stops being a draft; leave a line out rather than guess it.

| What | Result |
|---|---|
| Boots with `fastboot boot` (boot image only) | |
| Boots from the boot partition after the device zip | |
| Display, touch | |
| Wi-Fi | |
| Mobile data, calls | |
| Camera | |
| Audio | |
| Battery, charging | |
| Time to first boot | |

## Known gaps

- Not installed on any phone yet: the zips were tested in a chroot of LineageOS recovery and the boot image in qemu,
  not on a 6T.
- The first-PIN dialog is tested in a headless GNOME Shell (`first-pin.sh`), not yet on a freshly installed 6T.
  Until the PIN is chosen the account keeps the published password; SSH is off in the image.
- The kernel is a release candidate of Linux 7.4 for the sdm845 (see `fajita-mainline.md` in the sources for what
  does and does not work).
- What the device zip carries over from Nura's build and what it leaves out is in its report; this release does not
  repeat it.

## VibeOS's session is the fallback

The image carries both sessions. If Atoll's session does not start, choose VibeOS's at the login screen, or build the
image again with `ATOLL_DEFAULT_SESSION=vibeos` (workflow input `session` of `image.yml`).
