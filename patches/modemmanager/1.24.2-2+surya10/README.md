# ModemManager 1.24.2-2+surya10

The ModemManager of the POCO X3 NFC (surya) image since VibeOS 0.1.5: Debian's `modemmanager` 1.24.2-2 with ten
patches on top. 0001-0007 are [1.24.2-2+surya6](../1.24.2-2+surya6/)'s, byte for byte; 0008-0010 are new, for the
POCO's Qualcomm modem (QMI).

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

`series` lists them in order. Debian's 1.24.2-2 has no `debian/patches` of its own. 0008's description line still
says 3 s; its code and the text under that line say 1 s, which is what the shipped build has.

## Base

Debian source package `modemmanager` 1.24.2-2 (`modemmanager_1.24.2-2.dsc`, sha256
`51f3682ceb1f0ba154107d9cf2f75218b332823be19302c875d8d6874f1694a2`).

## Rebuild

    apt-get source modemmanager=1.24.2-2    # or dget the .dsc from snapshot.debian.org
    cd modemmanager-1.24.2
    mkdir -p debian/patches
    cp PATCHES/modemmanager/1.24.2-2+surya10/*.patch debian/patches/
    cp PATCHES/modemmanager/1.24.2-2+surya10/series debian/patches/series
    dch -v 1.24.2-2+surya10 -D unstable "VibeOS: QMI fixes for the POCO X3 NFC"
    DEB_BUILD_PROFILES="nocheck nodoc" DEB_BUILD_OPTIONS="nocheck nodoc" \
        dpkg-buildpackage -b -uc -us        # on arm64 (or in an arm64 chroot)

The shipped build used those profiles, in an arm64 Debian sid chroot; its changelog has an entry for each build from
+surya5 to +surya10, where the `dch` line above adds a single one.

## Shipped in

- `modemmanager`, `libmm-glib0` and `gir1.2-modemmanager-1.0` 1.24.2-2+surya10, in the POCO X3 NFC device image
  (`vibeos-device-poco` 0.1.5 and 0.1.6), installed over the system image's +surya3. sha256:
  - `modemmanager_1.24.2-2+surya10_arm64.deb` `ca5f6cf3f48a63f986642b39cd7f412076c458cf9800b6455463e67d329ffd5f`
  - `libmm-glib0_1.24.2-2+surya10_arm64.deb` `52a5e34ba8c75b0f36dc4e09b36f065f37605b536d18ae3e9f6a25fd1efd625a`
  - `gir1.2-modemmanager-1.0_1.24.2-2+surya10_arm64.deb` `c17fcfbf46d42a7374e1e603791121a27afe9370fe2b0689ff4bf9e47ad24601`

## Licence

GPL-2.0-or-later (the daemon and its plugins, which these patches change); libmm-glib is LGPL-2.1-or-later. See
Debian's `debian/copyright`.

## How this set was checked

Debian's 1.24.2-2 (the .dsc above and the files it lists, sums checked) with these ten applied in order, without
fuzz, changes nine files under `src/`. The build tree's source outside `debian/` is Debian's 1.24.2-2 (dpkg-source
unapplied the patches after the build), and its `debian/patches` holds these ten files and this `series`, byte for
byte. The three shipped .debs are byte-identical to that build's output and are the ones its `.changes` lists; 0.1.5
and 0.1.6 ship the same three files. The shipped daemon carries the log lines that 0006 and 0009 add.
