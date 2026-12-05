#!/bin/sh
# image/sleepd/build.sh OUTDIR: the phones' sleep daemon (sleepd.c) built for arm64 in the build chroot (BUILD_CHROOT,
# made by build-chroot.sh: Debian sid with GLib's headers; qemu-user on an amd64 machine), once per phone:
#   OUTDIR/s10e-sleepd   the Galaxy S10e's: /etc/s10e-sleepd.conf, s10e.nosleep, Wi-Fi wake IRQ brcmf_host_wake
#   OUTDIR/r8s-sleepd    the Galaxy S20 FE's: /etc/r8s-sleepd.conf, r8s.nosleep, no Wi-Fi wake IRQ (ath11k has none)
# and OUTDIR/sleepd.txt with their sha256. Run as root (the chroot's mounts go in a private mount namespace).
set -eu
OUTD=${1:?OUTDIR}
T=$(cd "$(dirname "$0")" && pwd)
[ ! -f "$T/../local.conf" ] || . "$T/../local.conf"
O=${VIBEOS_OUT:-}
CHROOT=${BUILD_CHROOT:-$O/work/build-chroot}
[ "$(id -u)" = 0 ] || { echo "run as root (sudo)" >&2; exit 1; }
[ -x "$CHROOT/usr/bin/cc" ] && [ -x "$CHROOT/usr/bin/pkg-config" ] || { echo "$CHROOT: no cc or pkg-config (BUILD_CHROOT, build-chroot.sh)" >&2; exit 1; }
[ -n "${VIBEOS_BUILD_NS:-}" ] || exec env VIBEOS_BUILD_NS=1 unshare -m --propagation private sh "$0" "$@"
mkdir -p "$OUTD"
B=$(mktemp -d "$CHROOT/tmp/sleepd.XXXXXX") || exit 1
trap 'rm -rf "${B:?}"' EXIT
cp "$T/sleepd.c" "$B/"
mount -t proc proc "$CHROOT/proc"; mount --bind /dev "$CHROOT/dev"
W='-std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -DGLIB_VERSION_MIN_REQUIRED=GLIB_VERSION_2_74 -DGLIB_VERSION_MAX_ALLOWED=GLIB_VERSION_2_74'
for d in 's10e-sleepd:/etc/s10e-sleepd.conf:s10e.nosleep:brcmf_host_wake' 'r8s-sleepd:/etc/r8s-sleepd.conf:r8s.nosleep:none'; do
	IFS=: read -r name conf arg irq << X
$d
X
	chroot "$CHROOT" /usr/bin/env -i PATH=/usr/bin:/bin LC_ALL=C.UTF-8 sh -c "cd /tmp/${B##*/} && cc $W \
		-DCONF='\"$conf\"' -DNOSLEEP_ARG='\"$arg\"' -DWIFI_WAKE_IRQ='\"$irq\"' \
		\$(pkg-config --cflags gio-2.0 gio-unix-2.0) sleepd.c -o $name \$(pkg-config --libs gio-2.0 gio-unix-2.0) && strip $name"
	[ "$(od -An -tx1 -j18 -N2 "$B/$name" | tr -d ' ')" = b700 ] || { echo "$name: not an arm64 binary" >&2; exit 1; }
	install -m 755 "$B/$name" "$OUTD/$name"
done
(cd "$OUTD" && sha256sum s10e-sleepd r8s-sleepd) > "$OUTD/sleepd.txt"
cat "$OUTD/sleepd.txt"
