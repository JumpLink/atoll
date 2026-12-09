#!/bin/sh
# 90_vibeos.gschema.override turns GNOME's own fingerprint login and unlock off (org.gnome.login-screen
# enable-fingerprint-authentication, gdm3's schema), for the session and for GDM's login screen, so that only the
# lock screen and Settings ever claim the sensor: compiled with gdm3's schema (the installed one, else a stand-in with
# its key and its default, true), the key reads false; and GDM's own dconf defaults for its login screen, where
# installed, set nothing over it.
# $1: the session project's source directory, $2: the build directory (absolute), where the test makes its own
# directory, the only place it writes or removes.
set -eu
src=${1:?source directory}
build=${2:?build directory}
case $build in /?*) [ -d "$build" ] || { echo "fingerprint-login-screen: no build directory $build" >&2; exit 1; } ;;
*) echo "fingerprint-login-screen: the build directory must be absolute" >&2; exit 1 ;;
esac
t=$(mktemp -d "$build/fingerprint-login-screen.XXXXXX")
case $t in "$build"/fingerprint-login-screen.??????) ;; *) echo "fingerprint-login-screen: no directory ($t)" >&2; exit 1 ;; esac
trap 'rm -rf -- "${t:?}"' EXIT

schema=/usr/share/glib-2.0/schemas/org.gnome.login-screen.gschema.xml
if [ -f "$schema" ]; then
	cp "$schema" "$t/"
	echo "gdm3's schema: $schema"
else
	cat > "$t/org.gnome.login-screen.gschema.xml" << 'XML'
<schemalist>
  <schema id="org.gnome.login-screen" path="/org/gnome/login-screen/">
    <key name="enable-fingerprint-authentication" type="b"><default>true</default></key>
  </schema>
</schemalist>
XML
	echo "gdm3's schema not installed: a stand-in with its key"
fi
cp "$src/90_vibeos.gschema.override" "$t/"
# not --strict: the override's other schemas (GNOME's desktop ones) need not be here
glib-compile-schemas "$t" 2> "$t/compile.log" || { cat "$t/compile.log" >&2; exit 1; }
fails=0
v=$(env -u DBUS_SESSION_BUS_ADDRESS GSETTINGS_SCHEMA_DIR="$t" GSETTINGS_BACKEND=memory \
	gsettings get org.gnome.login-screen enable-fingerprint-authentication)
if [ "$v" = false ]; then
	echo "PASS enable-fingerprint-authentication is false"
else
	echo "FAIL enable-fingerprint-authentication is $v"
	fails=$((fails + 1))
fi
# GDM's login screen: its dconf profile puts these over the schema's defaults; none may turn it back on
for f in /usr/share/gdm/greeter.dconf-defaults /etc/gdm3/greeter.dconf-defaults /usr/share/gdm/dconf/*; do
	[ -f "$f" ] || continue
	if grep -Eq '^[[:space:]]*enable-fingerprint-authentication[[:space:]]*=[[:space:]]*true' "$f"; then
		echo "FAIL $f turns it on for GDM's login screen"
		fails=$((fails + 1))
	else
		echo "PASS $f leaves it alone"
	fi
done
[ $fails = 0 ] && echo "all passed" || { echo "$fails FAILED"; exit 1; }
