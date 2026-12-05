# ModemManager 1.24.2-2+surya12

[1.24.2-2+surya11](../1.24.2-2+surya11/)'s eleven patches, with what 0001 and 0005-0009 change kept to the modem
the `qcom-soc` plugin drives, the POCO X3 NFC's over QRTR (`mm_base_modem_get_plugin ()` names it; no udev tag
reaches that path). They were written for that modem, and some of them reached others: 0009's 1 s registration
recheck every modem, the Shannon AT phones' too. Any other modem now keeps upstream's behaviour for all six. 0010
(GPS without assistance) and 0011 (keypad tones while a call dials or rings out) stay for every modem, and 0002-0004
are +surya11's, byte for byte.

| Patch | What it does |
| --- | --- |
| `0001-qmi-retry-answer-while-call-in-setup.patch` | QMI: retry answering while a call is still in setup (`qcom-soc` only) |
| `0002-generic-net-port-cgact.patch` | generic bearer: connect a net port tagged `ID_MM_NET_CGACT` with `+CGACT` and `+CGCONTRDP` |
| `0003-generic-net-port-data.patch` | generic plugin: a net port tagged `ID_MM_NET_CGACT` is a data port |
| `0004-netlink-transaction-use-after-free.patch` | netlink: don't call a transaction's completion function after freeing it |
| `0005-qmi-bind-wds-clients-to-primary-subscription.patch` | QMI: bind each bearer WDS client to the primary subscription (`qcom-soc` only) |
| `0006-qmi-activate-primary-gw-provisioning-session.patch` | QMI: activate the primary GW provisioning session when there is none (`qcom-soc` only) |
| `0007-qmi-retry-start-network-while-emm-not-ready.patch` | QMI: retry Start Network while EMM is not ready right after attach (`qcom-soc` only) |
| `0008-qmi-short-timeout-for-init-location-indications.patch` | QMI: wait 1 s, not 10 s, for the two location indications read during modem init (`qcom-soc` only) |
| `0009-skip-unmapped-carrier-config-and-recheck-registration-sooner.patch` | skip the carrier config load when there is no carrier mapping file; while connecting, recheck the registration every second (`qcom-soc` only) |
| `0010-qmi-no-assisted-gps.patch` | QMI: GPS without assistance only (`GPS_NMEA`, `GPS_RAW`), never A-GPS (MSA, MSB) |
| `0011-base-call-send-dtmf-while-dialing-or-ringing-out.patch` | Call.SendDtmf while the call is dialing or ringing out too, not only once it is active: a voice menu that answers with early media takes keys before the call is answered |

`series` lists them in order. Debian's 1.24.2-2 has no `debian/patches` of its own. Each of the six gated patches
says so at the end of its description, and its code asks `mm_base_modem_get_plugin ()` where it acts: an answer is
tried once (0001), the connection skips the binding step and Start Network fails at once as upstream (0005, 0007), the
unlock check never activates a provisioning session (0006), the location indications are waited for 10 s (0008), the
carrier config is loaded and the registration rechecked after 3 s (0009). 0005 and 0007 share one helper in
`src/mm-bearer-qmi.c`, `modem_is_qcom_soc ()`: 0005 defines it, and 0007, whose code comes earlier in the file,
declares it first. 0008's description line, which said 3 s under +surya11, says 1 s now, as its code always had.

## Base

Debian source package `modemmanager` 1.24.2-2 (`modemmanager_1.24.2-2.dsc`, sha256
`51f3682ceb1f0ba154107d9cf2f75218b332823be19302c875d8d6874f1694a2`).

## Rebuild

    apt-get source modemmanager=1.24.2-2    # or dget the .dsc from snapshot.debian.org
    cd modemmanager-1.24.2
    mkdir -p debian/patches
    cp PATCHES/modemmanager/1.24.2-2+surya12/*.patch debian/patches/
    cp PATCHES/modemmanager/1.24.2-2+surya12/series debian/patches/series
    dch -v 1.24.2-2+surya12 -D unstable "VibeOS: QMI fixes for the POCO X3 NFC only, DTMF in early media"
    DEB_BUILD_PROFILES="nocheck nodoc" DEB_BUILD_OPTIONS="nocheck nodoc" \
        dpkg-buildpackage -b -uc -us        # on arm64 (or in an arm64 chroot)

The shipped build used those profiles, in an arm64 Debian sid chroot; its changelog has an entry for each build from
+surya5 to +surya12, where the `dch` line above adds a single one.

## Shipped in

Not yet: built 2026-12-05, to replace +surya11 wherever it goes (0.1.8): the POCO X3 NFC's device image (over the
system image's +surya3) and the Galaxy S10e's. The S10e's modem (Shannon, over AT) gets nothing of 0001 and 0005-0009
from it.

## Licence

GPL-2.0-or-later (the daemon and its plugins, which these patches change); libmm-glib is LGPL-2.1-or-later. See
Debian's `debian/copyright`.

## How this set was checked

0002-0004, 0010, 0011 and `series` are +surya11's files, byte for byte. 0001 and 0005-0009 were written again in order
on Debian's 1.24.2-2 tree: each of +surya11's applied (no fuzz), the gate added to what it had changed, and the patch
made again as the difference from the tree before it, its description kept with the gate's note added. The new set
applies to the pristine tree with no fuzz and gives the same tree. The build is +surya11's build tree with these in
`debian/patches` and the changelog entry above, built the same way (arm64 sid chroot, `nocheck nodoc`, -j3), and
`meson test` in its build directory: all 32 tests passed. GCC 14 reported no implicit declaration.
