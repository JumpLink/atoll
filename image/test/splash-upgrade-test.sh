#!/bin/sh
# splash-upgrade-test.sh: a device package's boot splash over an upgrade (splash/vibeos/keep-theme.preinst and
# keep-theme.postinst, in the maintainer scripts as build-device.sh puts them), run by the real dpkg in a made-up root
# (in a user namespace: no root needed). An earlier release's package, whose theme had another name ("earlier") and
# whose plymouthd.conf chose it, upgraded to one with the vibeos theme: a plymouthd.conf still choosing the earlier
# theme, changed otherwise or not, or choosing none, takes the package's (Theme=vibeos); one choosing a theme of no
# device package (the user's, plymouth-set-default-theme) is kept as it is, also over a reinstall; a fresh install has
# the package's. Needs dpkg, dpkg-deb and unshare.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
spl=$here/../splash/vibeos
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
export PATH="$PATH:/usr/sbin:/sbin"
PKG=vibeos-device-test
fail=0

# pkg NAME VERSION THEME: a device package as build-device.sh makes it, as far as the splash goes: the theme,
# plymouthd.conf choosing it, and (the vibeos one) the maintainer scripts with the splash's parts
pkg() {
	d=$t/build-$1; mkdir -p "$d/DEBIAN" "$d/usr/share/plymouth/themes/$3" "$d/etc/plymouth"
	printf '[Plymouth Theme]\nName=%s\n' "$3" > "$d/usr/share/plymouth/themes/$3/$3.plymouth"
	printf '[Daemon]\nTheme=%s\n# pixel for pixel\nDeviceScale=1\n' "$3" > "$d/etc/plymouth/plymouthd.conf"
	printf 'Package: %s\nVersion: %s\nArchitecture: all\nMaintainer: test <test@example.org>\nDescription: test\n' \
		$PKG "$2" > "$d/DEBIAN/control"
	if [ "$3" = vibeos ]; then
		{ printf '#!/bin/sh\nset -e\nif [ "$1" = install ] || [ "$1" = upgrade ]; then\n\t:\nfi\n'
		  sed "s/@PACKAGE@/$PKG/g" "$spl/keep-theme.preinst"; printf 'exit 0\n'; } > "$d/DEBIAN/preinst"
		{ printf '#!/bin/sh\nset -e\nif [ "$1" = configure ]; then\n'; cat "$spl/keep-theme.postinst"
		  printf 'fi\nexit 0\n'; } > "$d/DEBIAN/postinst"
		chmod 755 "$d/DEBIAN/preinst" "$d/DEBIAN/postinst"
		sh -n "$d/DEBIAN/preinst"; sh -n "$d/DEBIAN/postinst"
	fi
	dpkg-deb --root-owner-group -Zgzip -b "$d" "$t/$1.deb" > /dev/null
}
pkg earlier 1:0.1.6 earlier
pkg vibeos 1:0.1.7 vibeos
R=$t/root
fresh() { rm -rf "$R"; mkdir -p "$R/var/lib/dpkg/info" "$R/var/lib/dpkg/updates" "$R/etc/plymouth"; : > "$R/var/lib/dpkg/status"; }
dp() { unshare -r dpkg --root="$R" --force-script-chrootless --log=/dev/null -i "$t/$1.deb" > "$t/dpkg.log" 2>&1 ||
	{ echo "FAIL: dpkg -i $1:"; sed 's/^/    /' "$t/dpkg.log"; fail=1; }; }
conf() { cat "$R/etc/plymouth/plymouthd.conf"; }
ok() { if [ "$2" = yes ]; then echo "ok: $1"; else echo "FAIL: $1"; echo "    plymouthd.conf: $(conf | tr '\n' '|')"; fail=1; fi; }
is() { [ "$(conf)" = "$1" ] && echo yes || echo no; }
PKGCONF=$(printf '[Daemon]\nTheme=vibeos\n# pixel for pixel\nDeviceScale=1')
clean() { [ ! -e "$R/usr/share/plymouth/themes/earlier" ] && [ ! -e "$R/etc/plymouth/plymouthd.conf.vibeos-kept" ] &&
	[ -f "$R/usr/share/plymouth/themes/vibeos/vibeos.plymouth" ] && echo yes || echo no; }

fresh; dp vibeos
ok "a fresh install: the package's plymouthd.conf" "$(is "$PKGCONF")"

fresh; dp earlier; dp vibeos
ok "the earlier release's plymouthd.conf: the package's, choosing vibeos" "$(is "$PKGCONF")"
ok "  the earlier theme gone, nothing left behind" "$(clean)"

fresh; dp earlier
printf '[Daemon]\nTheme=earlier\nDeviceScale=2\nShowDelay=1\n' > "$R/etc/plymouth/plymouthd.conf"
dp vibeos
ok "one still choosing the earlier theme, changed otherwise: the package's" "$(is "$PKGCONF")"

fresh; dp earlier
printf '[Daemon]\nDeviceScale=1\n' > "$R/etc/plymouth/plymouthd.conf"
dp vibeos
ok "one choosing no theme: the package's" "$(is "$PKGCONF")"

OWN=$(printf '# the user chose this\n[Daemon]\nTheme=spinner\nShowDelay=0')
fresh; dp earlier
printf '%s\n' "$OWN" > "$R/etc/plymouth/plymouthd.conf"
dp vibeos
ok "the user's own theme: kept as it is" "$(is "$OWN")"
ok "  the earlier theme gone, nothing left behind" "$(clean)"

OWN2=$(printf '[Daemon]\n  Theme = bgrt\n')
fresh; dp vibeos
printf '%s\n' "$OWN2" > "$R/etc/plymouth/plymouthd.conf"
dp vibeos
ok "a reinstall over the user's theme: kept" "$(is "$OWN2")"
printf '[Daemon]\nTheme=vibeos\nDeviceScale=3\n' > "$R/etc/plymouth/plymouthd.conf"
dp vibeos
ok "a reinstall over the vibeos theme: the package's" "$(is "$PKGCONF")"
exit $fail
