#!/bin/sh
# build-mobile-deb.sh MOBILE.tar VERSION OUTDIR [LIBSHELL]: vibeos-mobile-shell_VERSION_arm64.deb, the phones'
# /opt/gnome-mobile as a package (the VibeOS archive's system component). Up to 0.1.8 the system image unpacked it
# from build-mobile.sh's tar (build-system.sh's MOBILE) and no package owned it, so nothing could update it.
#
#   image/build-mobile-deb.sh gnome-mobile-20261117-0005.tar 51.1.mobile.22-1+vibeos1 out/ libshell-51.so
#
# The tree is MOBILE's, file for file. LIBSHELL, when given, takes the place of its lib/gnome-shell/libshell-51.so: a
# libshell-51.so built from the same tag with more of patches/gnome-shell (the shell's JavaScript is a GResource in
# it), with build-mobile.sh's RUNPATH. lib/gnome-shell/libshell-51.so.before-osk-top, a leftover nothing loads, is left
# out (and left alone where it is).
#
# Depends: dpkg-shlibdeps over the ELF files of the tree but NODEPS (below), in the arm64 build chroot (BUILD_CHROOT,
# read-only, in bwrap; qemu-user on a PC), where the tree's own libraries (its RUNPATH: mutter-mobile's
# libmutter-51.so.0 has the soname of Debian's mutter) are private; then the typelibs the shell imports at run time
# (GIR below: Debian's gnome-shell 51's, but its Mutter's, which the tree has, and those the base image adds for it).
# Nothing names Debian's mutter packages, which the phones hold. No Breaks or Replaces: before this package, nothing
# owned these files. Protected: removing it would take the phone's shell away.
#
# preinst (install or upgrade): a file of the tree on the system that is neither MOBILE's version nor this package's
# (a library installed by hand, say) is copied to /var/lib/vibeos-mobile-shell/replaced/STAMP/ before dpkg replaces
# it, and the copy is named on stderr. dpkg replaces each file by a rename, so a shell that is running keeps the
# library it loaded; the new one is the shell's at its next start.
#
# Settings: BUILD_CHROOT (default VIBEOS_OUT/work/build-chroot, as build-mobile.sh's: build-chroot.sh's chroot, which
# has dpkg-dev), TMPDIR.
set -eu
TAR=${1:?MOBILE.tar} VERSION=${2:?VERSION} OUTDIR=${3:?OUTDIR} LIBSHELL=${4:-}
T=$(cd "$(dirname "$0")" && pwd)
[ ! -f "$T/local.conf" ] || . "$T/local.conf"
CHROOT=${BUILD_CHROOT:-${VIBEOS_OUT:?set BUILD_CHROOT, or VIBEOS_OUT (image/local.conf)}/work/build-chroot}
PKG=vibeos-mobile-shell
PREFIX=opt/gnome-mobile
LEFTOVER=lib/gnome-shell/libshell-51.so.before-osk-top
# in the package, but not in its Depends: the tree's calendar server, which nothing starts (the session's D-Bus finds
# Debian gnome-shell's: /opt/gnome-mobile/share is not in XDG_DATA_DIRS), links Evolution Data Server 3.56's
# libedataserver-1.2.so.27; the phones have 3.62 (libedataserver-1.2-28), and sid's 27t64 is a leftover that goes.
# A rebuild of the tree against today's sid (build-mobile.sh) ends this
NODEPS=libexec/gnome-shell-calendar-server
# the typelibs the shell imports: Debian's gnome-shell 51.0-3 Depends, but gir1.2-mutter-51 (the tree has Meta-51,
# Clutter-51, Cogl-51 and Mtk-51), and image/base/packages' list for /opt/gnome-mobile
GIR="gjs (>= 1.90), gir1.2-accountsservice-1.0, gir1.2-adw-1, gir1.2-atk-1.0, gir1.2-atspi-2.0,
 gir1.2-gcr-4 (>= 3.90.0), gir1.2-gdesktopenums-3.0, gir1.2-gdkpixbuf-2.0, gir1.2-gdm-1.0, gir1.2-geoclue-2.0,
 gir1.2-glib-2.0 (>= 2.86.0), gir1.2-gly-2, gir1.2-gnomebg-4.0, gir1.2-gnomeqr-4.0,
 gir1.2-gnomebluetooth-3.0 (>= 42.3), gir1.2-gnomedesktop-4.0, gir1.2-graphene-1.0, gir1.2-gstreamer-1.0,
 gir1.2-gtk-4.0, gir1.2-gudev-1.0, gir1.2-gweather-4.0 (>= 4.1),
 gir1.2-freedesktop, gir1.2-ibus-1.0, gir1.2-nm-1.0, gir1.2-nma4-1.0, gir1.2-pango-1.0, gir1.2-polkit-1.0,
 gir1.2-rsvg-2.0, gir1.2-soup-3.0, gir1.2-upowerglib-1.0, gir1.2-camel-1.2, gir1.2-colord-1.0, gir1.2-ecal-2.0,
 gir1.2-edataserver-1.2, gir1.2-gck-1, gir1.2-gmenu-3.0, gir1.2-gnomeautoar-0.1, gir1.2-gnomedesktop-3.0,
 gir1.2-goa-1.0, gir1.2-gsound-1.0, gir1.2-gtk4layershell-1.0, gir1.2-ical-3.0, gir1.2-lfb-0.0,
 gsettings-desktop-schemas (>= 51), dconf-gsettings-backend | gsettings-backend"
[ -f "$TAR" ] || { echo "$TAR: no such tar" >&2; exit 1; }
[ -z "$LIBSHELL" ] || [ -f "$LIBSHELL" ] || { echo "$LIBSHELL: no such library" >&2; exit 1; }
[ -x "$CHROOT/usr/bin/dpkg-shlibdeps" ] || { echo "$CHROOT: no dpkg-shlibdeps (BUILD_CHROOT)" >&2; exit 1; }
command -v bwrap > /dev/null || { echo "needs bwrap" >&2; exit 1; }
mkdir -p "$OUTDIR"
W=$(mktemp -d "${TMPDIR:-/tmp}/mobile-deb.XXXXXX")
trap 'rm -rf "${W:?}"' EXIT
D=$W/src/debian/$PKG
# DEBIAN first: dpkg-shlibdeps knows a package's tree (its private libraries, $ORIGIN) by it
mkdir -p "$D/DEBIAN" "$W/old"

# 1. the tree: MOBILE's, LIBSHELL in place, the leftover out; MOBILE's own checksums for the preinst
tar -C "$D" --no-same-owner -xpf "$TAR" "$PREFIX"
tar -C "$W/old" --no-same-owner -xpf "$TAR" "$PREFIX"
rm -f "$D/$PREFIX/$LEFTOVER"
if [ -n "$LIBSHELL" ]; then
	install -m 755 "$LIBSHELL" "$D/$PREFIX/lib/gnome-shell/libshell-51.so"
fi

# 2. Depends: dpkg-shlibdeps in the chroot (its dpkg database names the packages); the tree's ELF files
cat > "$W/src/debian/control" <<EOF
Source: $PKG
Maintainer: pulpoff <pashkovsky@gmail.com>

Package: $PKG
Architecture: arm64
EOF
(cd "$D" && find . -path ./DEBIAN -prune -o -type f -print) | sed 's|^\./||' | LC_ALL=C sort > "$W/files"
: > "$W/elf"
while IFS= read -r f; do
	[ "$f" != "$PREFIX/$NODEPS" ] || continue
	[ "$(head -c 4 "$D/$f" | od -An -c | tr -d ' \n')" != '177ELF' ] || echo "debian/$PKG/$f" >> "$W/elf"
done < "$W/files"
[ -s "$W/elf" ] || { echo "no ELF files in $TAR" >&2; exit 1; }
# shellcheck disable=SC2046
nice -n 19 bwrap --ro-bind "$CHROOT" / --tmpfs /tmp --proc /proc --dev /dev --bind "$W/src" /mnt --chdir /mnt \
	--die-with-parent --unshare-pid env -i PATH=/usr/bin:/bin LANG=C.UTF-8 \
	dpkg-shlibdeps -O -l/$PREFIX/lib -l/$PREFIX/lib/mutter-51 -l/$PREFIX/lib/gnome-shell \
	-l/$PREFIX/lib/gnome-shell/girepository-1.0 $(sed 's/^/-e/' "$W/elf") > "$W/substvars" 2> "$W/shlibdeps.log" ||
	{ cat "$W/shlibdeps.log" >&2; exit 1; }
SHLIBS=$(sed -n 's/^shlibs:Depends=//p' "$W/substvars")
[ -n "$SHLIBS" ] || { echo "dpkg-shlibdeps gave no Depends" >&2; cat "$W/shlibdeps.log" >&2; exit 1; }
if printf '%s\n' "$SHLIBS" | tr ',' '\n' | grep -Eq '(^| )(libmutter-|gir1\.2-mutter-|mutter-common)'; then
	echo "dpkg-shlibdeps named Debian's mutter: $SHLIBS" >&2; exit 1
fi

# 3. the documentation: where the tree comes from, the licence
DOC=$D/usr/share/doc/$PKG
mkdir -p "$DOC"
cat > "$DOC/copyright" <<EOF
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: mutter-mobile, gnome-shell-mobile (World/MobileShell, tag 51.1.mobile.22)
Source: https://gitlab.gnome.org/World/MobileShell
Comment: Built with the changes in https://github.com/pulpoff/vibeos (patches/mutter, patches/gnome-shell; the
 README there says which of them this build has).

Files: *
Copyright: The GNOME Project and the mutter and GNOME Shell contributors
License: GPL-2.0-or-later
 On Debian systems, the complete text of the GNU General Public License version 2 can be found in
 /usr/share/common-licenses/GPL-2.
EOF
{
	echo "$PKG ($VERSION) unstable; urgency=medium"
	echo
	lib=
	[ -z "$LIBSHELL" ] || lib=", lib/gnome-shell/libshell-51.so md5 $(md5sum < "$LIBSHELL" | cut -c1-32)"
	echo "  * /opt/gnome-mobile from $(basename "$TAR")$lib."
	echo
	echo " -- pulpoff <pashkovsky@gmail.com>  $(date -R)"
} | gzip -9n > "$DOC/changelog.Debian.gz"
chmod 644 "$DOC/copyright" "$DOC/changelog.Debian.gz"
# owners and modes as dpkg-deb --root-owner-group makes them: root, the tar's modes without group or other write
chmod -R go-w "$D"

# 4. the control area: control, md5sums, preinst
SIZE=$(du -sk --exclude=DEBIAN "$D" | cut -f1)
cat > "$D/DEBIAN/control" <<EOF
Package: $PKG
Version: $VERSION
Architecture: arm64
Maintainer: pulpoff <pashkovsky@gmail.com>
Installed-Size: $SIZE
Depends: $SHLIBS, $(printf '%s' "$GIR" | tr '\n' ' ' | sed 's/  */ /g')
Section: gnome
Priority: optional
Protected: yes
Homepage: https://github.com/pulpoff/vibeos
Description: GNOME Shell mobile for VibeOS phones
 The mobile shell project's mutter-mobile and gnome-shell-mobile (51.1.mobile.22)
 with VibeOS's changes, in /opt/gnome-mobile, where the vibeos session's shell
 runs from on a phone (the session's drop-in, 50-mobile.conf). GDM and other
 sessions keep Debian's GNOME Shell and mutter.
EOF
(cd "$D" && find . -path ./DEBIAN -prune -o -type f -printf '%P\n' | LC_ALL=C sort | xargs -d '\n' md5sum) \
	> "$D/DEBIAN/md5sums"
{
	cat <<'EOF'
#!/bin/sh
# vibeos-mobile-shell preinst: before dpkg replaces /opt/gnome-mobile, a file that is neither the image's version nor
# this package's (installed by hand) is copied aside, to /var/lib/vibeos-mobile-shell/replaced/STAMP/
set -e
case "$1" in install | upgrade) ;; *) exit 0 ;; esac
stamp=$(date +%Y%m%d-%H%M%S)
aside=/var/lib/vibeos-mobile-shell/replaced/$stamp
# on an upgrade, the installed version's files are no one's by hand either
cur=$(dpkg-query --control-path vibeos-mobile-shell md5sums 2> /dev/null || true)
n=0
while read -r old new path; do
	f=/$path
	[ -f "$f" ] && [ ! -L "$f" ] || continue
	sum=$(md5sum < "$f" | cut -c1-32)
	[ "$sum" != "$old" ] && [ "$sum" != "$new" ] || continue
	[ -z "$cur" ] || [ ! -f "$cur" ] || ! grep -qxF "$sum  $path" "$cur" || continue
	mkdir -p "$aside/${path%/*}"
	cp -p "$f" "$aside/$path"
	echo "vibeos-mobile-shell: $f was neither the image's nor this package's ($sum): a copy is in $aside" >&2
	n=$((n + 1))
done <<'LIST'
EOF
	while IFS= read -r f; do
		case $f in "$PREFIX"/*) ;; *) continue ;; esac
		new=$(md5sum < "$D/$f" | cut -c1-32)
		old=$new
		[ ! -f "$W/old/$f" ] || old=$(md5sum < "$W/old/$f" | cut -c1-32)
		printf '%s %s %s\n' "$old" "$new" "$f"
	done < "$W/files"
	cat <<'EOF'
LIST
[ "$n" = 0 ] || echo "vibeos-mobile-shell: $n file(s) kept in $aside" >&2
exit 0
EOF
} > "$D/DEBIAN/preinst"
chmod 755 "$D/DEBIAN/preinst"

# 5. the package
dpkg-deb --root-owner-group -Zxz --build "$D" "$OUTDIR/${PKG}_${VERSION}_arm64.deb" > /dev/null
echo "$OUTDIR/${PKG}_${VERSION}_arm64.deb"
echo "Depends: $SHLIBS"
