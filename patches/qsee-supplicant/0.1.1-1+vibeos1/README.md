# qsee-supplicant 0.1.1-1+vibeos1

Dawid Wróbel's qsee-supplicant 0.1.1 (github.com/wrobelda/qsee-supplicant): the listener daemon that QSEECOM trusted
apps call back into (their storage, in `/var/lib/qsee-supplicant`), over the kernel's QSEECOM TEE driver
(`qcom_qseecom_tee`, `/dev/teeprivN`). On the POCO X3 NFC the fingerprint sensor's TA keeps its enrolled prints
through it, so it must run before fprintd loads that TA. Its own Debian packaging, with one change:

| Patch | What it does |
| --- | --- |
| `vibeos-start-with-the-qseecom-tee.patch` | `debian/qsee-supplicant.udev` (installed as `/usr/lib/udev/rules.d/60-qsee-supplicant.rules`): a `/dev/teeprivN` of `qcom_qseecom_tee` pulls `qsee-supplicant.service` in (`SYSTEMD_WANTS`), so it runs on a phone with that TEE and nowhere else; the unit stays not enabled (upstream's `dh_installsystemd --no-enable --no-start`). A changelog entry. |

`series` lists it. It changes only `debian/`, which the upstream tree carries; apply it with `patch -p1`.

## Base

Upstream tag `v0.1.1` (`5ea41d1b3c98edd03ad4e643b3bc72ff72cee074`); the three commits after it up to `36e0668`, which
the phone ran before this package, change only CI files and the README. `qsee-supplicant_0.1.1.orig.tar.gz` is
`git archive --prefix=qsee-supplicant-0.1.1/ v0.1.1 | gzip -n -9` (sha256
`904a35f8e9b20b0c8c60a9ecd0d94b9e2d0b9a794bd20e719a3e3f3b135765f6`).

## Rebuild

    git clone https://github.com/wrobelda/qsee-supplicant.git && cd qsee-supplicant
    git archive --format=tar --prefix=qsee-supplicant-0.1.1/ v0.1.1 | gzip -n -9 > ../qsee-supplicant_0.1.1.orig.tar.gz
    cd .. && tar -xf qsee-supplicant_0.1.1.orig.tar.gz && cd qsee-supplicant-0.1.1
    patch -p1 < PATCHES/qsee-supplicant/0.1.1-1+vibeos1/vibeos-start-with-the-qseecom-tee.patch
    dpkg-buildpackage -us -uc -F           # arm64, Debian sid; runs the upstream tests (make check)

## Shipped in

The archive's system component from VibeOS 1:0.1.8+2, with `vibeos-fingerprint-qsee` (the POCO X3 NFC's fingerprint
sensor). Not in an image yet.

## Licence

BSD-2-Clause (`debian/copyright`: Dawid Wróbel; `handle_db` from OP-TEE's tee-supplicant, Linaro).

## How this set was checked

Built on arm64 (Debian sid chroot) from the orig tarball above and the upstream tree with this patch applied;
upstream's tests ran in the build (`make check`: protocol, notify and application loader tests OK). The package
holds the rule as `/usr/lib/udev/rules.d/60-qsee-supplicant.rules`, and its maintainer scripts are
`dh_installsystemd`'s with `--no-enable --no-start` (the service is enabled only if it already was). Installed with
`vibeos-fingerprint-qsee` on the 0.1.8 POCO root (desk) and on a POCO X3 NFC: `udevadm verify` reads the rule
cleanly, and on the phone `/dev/teepriv0` carries `SYSTEMD_WANTS=qsee-supplicant.service`.
