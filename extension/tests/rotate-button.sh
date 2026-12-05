#!/bin/sh
# rotate-button.sh SOURCE_DIR [SHELL] [SHOTS] [WxH] [DENSITY]: the rotation suggestion's button (rotatebutton.js) as it
# is drawn, in a headless GNOME Shell of the test's own (rotate-button.js, its automation script): its corner on the
# screen as it is laid out (WxH, the phone's 1080x2280 by default, or 2280x1080 for a landscape screen), its fade in,
# the phone in it turning, its fade out, and a tap. SHELL as in auth-prompt.sh; pictures go to SHOTS when given, named
# after the screen and DENSITY (VIBEOS_DENSITY, 3 by default).
#
# Not run by meson: it starts a whole shell. Everything it runs is its own (a session bus, the runtime directory, HOME
# and XDG directories in a temporary directory, settings in memory): it never touches a session that is running.
set -eu
src=$(cd "$1" && pwd)
shell=${2:-gnome-shell}
shots=${3:-}
size=${4:-1080x2280}
density=${5:-3}
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
mkdir "$t/home" "$t/data" "$t/config" "$t/cache" "$t/shots"
mkdir -m 700 "$t/run"
cp -a "$src" "$t/ext"
cp "$here/rotate-button.js" "$t/"
env -i PATH=/usr/bin:/bin HOME="$t/home" XDG_RUNTIME_DIR="$t/run" XDG_DATA_HOME="$t/data" \
	XDG_CONFIG_HOME="$t/config" XDG_CACHE_HOME="$t/cache" XDG_DATA_DIRS="/usr/local/share:/usr/share" \
	GSETTINGS_BACKEND=memory ${GSETTINGS_SCHEMA_DIR:+GSETTINGS_SCHEMA_DIR="$GSETTINGS_SCHEMA_DIR"} \
	${GI_TYPELIB_PATH:+GI_TYPELIB_PATH="$GI_TYPELIB_PATH"} ${LD_LIBRARY_PATH:+LD_LIBRARY_PATH="$LD_LIBRARY_PATH"} \
	${VIBEOS_TEST_EMULATED:+VIBEOS_TEST_EMULATED=1} \
	LANG=C.UTF-8 NO_AT_BRIDGE=1 GIO_USE_VFS=local VIBEOS_DENSITY="$density" ROTATE_SHOTS_PREFIX="$size-$density" \
	dbus-run-session -- timeout -k 10 600 "$shell" --headless --wayland --no-x11 --virtual-monitor "$size" \
	--automation-script "$t/rotate-button.js" > "$t/shell.log" 2>&1 || true
[ -z "$shots" ] || { mkdir -p "$shots" && cp "$t"/shots/*.png "$shots/" 2>/dev/null || true; }
grep '^TEST' "$t/shell.log" || true
if grep -q '^TEST ALL PASSED' "$t/shell.log"; then
	exit 0
fi
grep -A8 'JS ERROR\|Script failed' "$t/shell.log" || tail -30 "$t/shell.log"
exit 1
