#!/bin/sh
# background.sh: atoll-session's schema override makes GNOME's Adwaita wallpaper the default over VibeOS's parallax
# set (vibeos-launcher/parallax/95_vibeos-parallax-solar-system) and Debian's desktop-base, both compiled next to it
# as libglib2.0's trigger compiles /usr/share/glib-2.0/schemas.
#
# background.sh [SCHEMAS]   SCHEMAS: where org.gnome.desktop.background's schema is (/usr/share/glib-2.0/schemas)
set -eu

here=$(cd "$(dirname "$0")" && pwd)
schemas=${1:-/usr/share/glib-2.0/schemas}
FAILS=0
ok() { echo "  ok: $*"; }
fail() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }

t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT

cp "$schemas/org.gnome.desktop.background.gschema.xml" "$schemas/org.gnome.desktop.screensaver.gschema.xml" \
	"$schemas"/org.gnome.desktop.enums.xml "$t/"
cp "$here/../../vibeos-launcher/parallax/95_vibeos-parallax-solar-system.gschema.override" "$t/"
cat >"$t/10_desktop-base.gschema.override" <<'EOF'
[org.gnome.desktop.background]
picture-uri='file:///usr/share/images/desktop-base/desktop-background.xml'
[org.gnome.desktop.screensaver]
picture-uri='file:///usr/share/images/desktop-base/desktop-lockscreen.xml'
EOF

echo "atoll background"

get() { GSETTINGS_SCHEMA_DIR=$t GSETTINGS_BACKEND=memory gsettings get "$1" "$2"; }
want() { # SCHEMA KEY VALUE
	v=$(get "$1" "$2")
	if [ "$v" = "'$3'" ]; then ok "$1 $2 = $3"; else fail "$1 $2 = $v, not '$3'"; fi
}

glib-compile-schemas --strict "$t"
want org.gnome.desktop.background picture-uri file:///usr/share/vibeos-launcher/parallax/solar-system/wallpaper.jpg

cp "$here/../session/96_atoll-gnome-background.gschema.override" "$t/"
glib-compile-schemas --strict "$t" || fail "the override does not compile"
want org.gnome.desktop.background picture-uri file:///usr/share/backgrounds/gnome/adwaita-l.jxl
want org.gnome.desktop.background picture-uri-dark file:///usr/share/backgrounds/gnome/adwaita-d.jxl
want org.gnome.desktop.background picture-options zoom
want org.gnome.desktop.screensaver picture-uri file:///usr/share/backgrounds/gnome/adwaita-l.jxl

# the override names GNOME's defaults: the schema's own, as gnome-backgrounds ships them
for k in picture-uri picture-uri-dark; do
	d=$(sed -n "/name=\"$k\"/,/<\/key>/p" "$schemas/org.gnome.desktop.background.gschema.xml" |
		sed -n 's:.*<default>\(.*\)</default>.*:\1:p')
	v=$(get org.gnome.desktop.background "$k")
	if [ "$d" = "$v" ]; then ok "$k is the schema's default"; else fail "$k = $v, the schema says $d"; fi
done

[ "$FAILS" -eq 0 ] && echo "all ok" || { echo "$FAILS FAILED"; exit 1; }
