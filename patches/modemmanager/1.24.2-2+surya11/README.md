# ModemManager 1.24.2-2+surya11

The ModemManager of the phones' images since VibeOS 0.1.8: [1.24.2-2+surya10](../1.24.2-2+surya10/)'s ten patches,
byte for byte, and 0011, which lets a call send keypad tones (DTMF) while it is dialing or ringing out.

| Patch | What it does |
| --- | --- |
| `0001-qmi-retry-answer-while-call-in-setup.patch` | QMI: retry answering while a call is still in setup |
| `0002-generic-net-port-cgact.patch` | generic bearer: connect a net port tagged `ID_MM_NET_CGACT` with `+CGACT` and `+CGCONTRDP` |
| `0003-generic-net-port-data.patch` | generic plugin: a net port tagged `ID_MM_NET_CGACT` is a data port |
| `0004-netlink-transaction-use-after-free.patch` | netlink: don't call a transaction's completion function after freeing it |
| `0005-qmi-bind-wds-clients-to-primary-subscription.patch` | QMI: bind each bearer WDS client to the primary subscription |
| `0006-qmi-activate-primary-gw-provisioning-session.patch` | QMI: activate the primary GW provisioning session when there is none |
| `0007-qmi-retry-start-network-while-emm-not-ready.patch` | QMI: retry Start Network while EMM is not ready right after attach |
| `0008-qmi-short-timeout-for-init-location-indications.patch` | QMI: wait 1 s, not 10 s, for the two location indications read during modem init |
| `0009-skip-unmapped-carrier-config-and-recheck-registration-sooner.patch` | skip the carrier config load when there is no carrier mapping file; while connecting, recheck the registration every second |
| `0010-qmi-no-assisted-gps.patch` | QMI: GPS without assistance only (`GPS_NMEA`, `GPS_RAW`), never A-GPS (MSA, MSB) |
| `0011-base-call-send-dtmf-while-dialing-or-ringing-out.patch` | Call.SendDtmf while the call is dialing or ringing out too, not only once it is active: a voice menu that answers with early media takes keys before the call is answered |

`series` lists them in order. Debian's 1.24.2-2 has no `debian/patches` of its own. 0008's description line still
says 3 s; its code and the text under that line say 1 s, which is what the shipped build has.

## Base

Debian source package `modemmanager` 1.24.2-2 (`modemmanager_1.24.2-2.dsc`, sha256
`51f3682ceb1f0ba154107d9cf2f75218b332823be19302c875d8d6874f1694a2`).

## Rebuild

    apt-get source modemmanager=1.24.2-2    # or dget the .dsc from snapshot.debian.org
    cd modemmanager-1.24.2
    mkdir -p debian/patches
    cp PATCHES/modemmanager/1.24.2-2+surya11/*.patch debian/patches/
    cp PATCHES/modemmanager/1.24.2-2+surya11/series debian/patches/series
    dch -v 1.24.2-2+surya11 -D unstable "VibeOS: QMI fixes for the POCO X3 NFC, DTMF in early media"
    DEB_BUILD_PROFILES="nocheck nodoc" DEB_BUILD_OPTIONS="nocheck nodoc" \
        dpkg-buildpackage -b -uc -us        # on arm64 (or in an arm64 chroot)

The shipped build used those profiles, in an arm64 Debian sid chroot; its changelog has an entry for each build from
+surya5 to +surya11, where the `dch` line above adds a single one.

## Shipped in

Not yet: built 2026-12-05 for the in-call keypad's early-media tones (0.1.8). To ship in the POCO X3 NFC's device
image (over the system image's +surya3, as +surya10 is) and, for the Galaxy S10e, in its own.

## Licence

GPL-2.0-or-later (the daemon and its plugins, which these patches change); libmm-glib is LGPL-2.1-or-later. See
Debian's `debian/copyright`.

## How this set was checked

0001-0010 are +surya10's files, byte for byte, and `series` lists 0011 after them. The build is +surya10's build
tree (Debian's 1.24.2-2) with 0011 added to `debian/patches` and the changelog entry above, built the same way.
