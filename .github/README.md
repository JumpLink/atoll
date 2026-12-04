# Atoll

**Atoll is a phone OS on Debian and GNOME Shell Mobile with GNOME's own look.** It is a fork of
[VibeOS](https://github.com/pulpoff/vibeos) that stays merged with it: the system underneath
(kernels, firmware, `patches/`, gnome-shell-mobile and mutter-mobile, the image build) is VibeOS's,
and our fixes to it go back to VibeOS as pull requests. What Atoll changes is on top:

- GNOME Mobile's own UI with Adwaita, made touch-ready with
  [Priel](https://github.com/JumpLink/priel), instead of a Material look;
- the phone functions of VibeOS's shell extension (always-on display, haptics, the Bluetooth agent,
  charging, …) without its home screen, dock and shade;
- GNOME's apps, changed through patch queues, plus [Curlew](https://github.com/JumpLink/curlew) for
  messages and [Lotsman](https://github.com/JumpLink/lotsman) as the voice assistant;
- Firefox ESR with postmarketOS's mobile configuration;
- Flatpak with Flathub and FlatPark configured by default.

## Status

Just started (December 2026). This repository is VibeOS's `main` with nothing of Atoll's own yet
except this file. VibeOS's [README](../README.md) describes the system as it is today. The first
device is the OnePlus 6T, with the kernel from
[linux-fajita](https://github.com/JumpLink/linux-fajita).

## Branches and merging

- `main`: Atoll. VibeOS's `main` is merged into it regularly.
- Fixes meant for VibeOS are made on a branch from VibeOS's `main`, one fix per pull request with
  its test, and offered at [pulpoff/vibeos](https://github.com/pulpoff/vibeos).
- This README lives in `.github/` so that VibeOS's own `README.md` stays unchanged and merges
  without conflicts.

## Licence

As VibeOS: MIT, see [LICENSE](../LICENSE), unless a file or patch says otherwise.
