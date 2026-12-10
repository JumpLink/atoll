#!/bin/sh
# system.sh OUT: Atoll's system image: VibeOS's image/build-system.sh with Atoll's inputs, then the default session.
#
#   sudo atoll/image/system.sh OUT
#
# OUT holds base.img (build-base.sh's) and inputs/ (fetch.sh's); the image is OUT/system/rootfs.img (the base is moved,
# not copied: it is a copy already), the build's logs OUT/logs/system-*. Atoll's differences from VibeOS's own build:
#   - KIT is make-kit.sh's (the GNOME apps of session/apps' switched roles stay: atoll-apps)
#   - EXTRA_DEBS carries Atoll's packages (fetch.sh), so atoll-session, the extension, the Flatpak defaults and the
#     archive's key and source are in the image
#   - the user's session is ATOLL_DEFAULT_SESSION (vibeos until Atoll's daily-use gate passes), not always vibeos
# The other settings are build-system.sh's (SYSTEM_VERSION 0.1.8, ALLOW_UPGRADES, ...).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
O=${1:?usage: system.sh OUT}
[ "$(id -u)" = 0 ] || { echo "run as root (sudo)" >&2; exit 1; }
O=$(cd "$O" && pwd)
SESSION=${ATOLL_DEFAULT_SESSION:-vibeos}
IN=$O/inputs
[ -f "$O/base.img" ] || { echo "$O/base.img: no base image" >&2; exit 1; }
set -- "$IN"/mobile/vibeos-mobile-shell_*_arm64.deb
[ $# = 1 ] && [ -f "$1" ] || { echo "$IN/mobile: not exactly one vibeos-mobile-shell" >&2; exit 1; }

mkdir -p "$O/system"
mv "$O/base.img" "$O/system/rootfs.img"
rm -rf "$O/kit"
sh "$here/make-kit.sh" "$O/kit"

# atoll-flatpak-defaults conflicts with gnome-software-plugin-deb (PackageKit's apt plugin: the System update does
# apt's work), which the base has; build-system.sh allows no other removal in its plan, so it goes first
M=$(mktemp -d)
trap 'umount "$M" 2>/dev/null || true; rmdir "$M"' EXIT
# build-base.sh shrinks the file system to its content; build-system.sh grows it to 12 GiB only afterwards, so grow it
# here the same way (it does it again, harmlessly)
e2fsck -fy "$O/system/rootfs.img" > /dev/null 2>&1 || [ $? -le 1 ]
truncate -s 12G "$O/system/rootfs.img"
resize2fs "$O/system/rootfs.img" > /dev/null 2>&1
mount -o loop "$O/system/rootfs.img" "$M"
chroot "$M" /usr/bin/env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin DEBIAN_FRONTEND=noninteractive \
	apt-get -y -q remove gnome-software-plugin-deb
# build-base.sh's Debian has a newer WebKitGTK than VibeOS's +neoN, and build-system.sh installs without
# --allow-downgrades; the r7 base it was written for held +neo1, and it lifts a hold on these two itself
# (the base has no apt lists: update first, with the host's resolv.conf, and no service starts)
mkdir -p "$M/tmp/wk"; cp "$IN"/webkit/*.deb "$M/tmp/wk/"
[ ! -e "$M/etc/resolv.conf" ] && [ ! -L "$M/etc/resolv.conf" ] || mv "$M/etc/resolv.conf" "$M/etc/resolv.conf.atoll"
cp -L /etc/resolv.conf "$M/etc/resolv.conf"
printf '#!/bin/sh\nexit 101\n' > "$M/usr/sbin/policy-rc.d"; chmod 755 "$M/usr/sbin/policy-rc.d"
chroot "$M" /usr/bin/env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin DEBIAN_FRONTEND=noninteractive \
	sh -c 'apt-get -q update && apt-get -y -q --allow-downgrades install /tmp/wk/*.deb && apt-mark hold libwebkitgtk-6.0-4 libjavascriptcoregtk-6.0-1'
rm -rf "$M/tmp/wk" "$M/usr/sbin/policy-rc.d" "$M"/var/lib/apt/lists/*_*
rm -f "$M/etc/resolv.conf"; [ ! -e "$M/etc/resolv.conf.atoll" ] && [ ! -L "$M/etc/resolv.conf.atoll" ] || mv "$M/etc/resolv.conf.atoll" "$M/etc/resolv.conf"
umount "$M"

VIBEOS_OUT=$O SYSTEM_VERSION=${SYSTEM_VERSION:-0.1.8} VDEBS=$IN/vdebs MUTTER=$IN/mutter SPEECH=$IN/speech WEBKIT=$IN/webkit \
	MOBILE_DEB=$1 EXTRA_DEBS=$IN/extra KIT=$O/kit \
	"$repo/image/build-system.sh" "$O/system/rootfs.img"

# the default session: build-system.sh writes vibeos
mount -o loop "$O/system/rootfs.img" "$M"
[ -f "$M/usr/share/wayland-sessions/$SESSION.desktop" ] || [ -f "$M/usr/share/xsessions/$SESSION.desktop" ] ||
	{ echo "no session $SESSION in the image" >&2; exit 1; }
F=$M/var/lib/AccountsService/users/user
sed -i "s/^Session=.*/Session=$SESSION/" "$F"
grep -qx "Session=$SESSION" "$F" || { echo "the user's Session= is not $SESSION" >&2; exit 1; }
echo "system: the user's session is $SESSION"
umount "$M"
echo "system: $O/system/rootfs.img, $(stat -c %s "$O/system/rootfs.img") bytes"
