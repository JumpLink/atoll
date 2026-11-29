#!/bin/sh
# auth-prompt.sh SOURCE_DIR [SHELL] [SHOTS] [WxH] [DENSITY]: the admin prompts as they are drawn (authprompt.js's
# views, authflow.js's flow) in a headless GNOME Shell of the test's own (auth-prompt.js, its automation script), with a
# stand-in for polkit's helper. SHELL as in keyboard-stale.sh (/opt/gnome-mobile/bin/gnome-shell with
# GSETTINGS_SCHEMA_DIR=/opt/gnome-mobile/share/glib-2.0/schemas on a VibeOS phone); pictures go to SHOTS when given,
# named after the screen (WxH, the phone's 1080x2280 by default) and DENSITY (VIBEOS_DENSITY, 3 by default; the Galaxy
# Tab S5e is 2560x1600 or 1600x2560 at 2).
#
# Not run by meson: it starts a whole shell. Everything it runs is its own (a session bus and a stand-in system bus,
# the runtime directory, HOME and XDG directories in a temporary directory, settings in memory): it never touches a
# session that is running, nor polkit.
set -eu
src=$(cd "$1" && pwd)
shell=${2:-gnome-shell}
shots=${3:-}
size=${4:-1080x2280}
density=${5:-3}
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
bus=
trap 'set +e; [ -z "$bus" ] || kill "$bus" 2>/dev/null; rm -rf "${t:?}"' EXIT
mkdir "$t/schemas" "$t/home" "$t/data" "$t/config" "$t/cache" "$t/shots"
mkdir -m 700 "$t/run"
cp -a "$src" "$t/ext"
cp "$here/auth-prompt.js" "$t/"
cp "$src/../vibeos-launcher/data/vibeos.Shell.gschema.xml" "$t/schemas/"
glib-compile-schemas "$t/schemas"
dbus-daemon --session --address="unix:path=$t/run/system_bus" --nofork --nopidfile >/dev/null 2>&1 &
bus=$!
sleep 0.5
env -i PATH=/usr/bin:/bin HOME="$t/home" XDG_RUNTIME_DIR="$t/run" XDG_DATA_HOME="$t/data" \
	XDG_CONFIG_HOME="$t/config" XDG_CACHE_HOME="$t/cache" XDG_DATA_DIRS="/usr/local/share:/usr/share" \
	GSETTINGS_BACKEND=memory GSETTINGS_SCHEMA_DIR="$t/schemas${GSETTINGS_SCHEMA_DIR:+:$GSETTINGS_SCHEMA_DIR}" \
	${GI_TYPELIB_PATH:+GI_TYPELIB_PATH="$GI_TYPELIB_PATH"} ${LD_LIBRARY_PATH:+LD_LIBRARY_PATH="$LD_LIBRARY_PATH"} \
	${VIBEOS_TEST_EMULATED:+VIBEOS_TEST_EMULATED=1} \
	LANG=C.UTF-8 NO_AT_BRIDGE=1 GIO_USE_VFS=local GDK_DEBUG=no-portals VIBEOS_DENSITY="$density" \
	AUTH_SHOTS_PREFIX="$size-$density" DBUS_SYSTEM_BUS_ADDRESS="unix:path=$t/run/system_bus" \
	dbus-run-session -- timeout -k 10 1800 "$shell" --headless --wayland --no-x11 --virtual-monitor "$size" \
	--automation-script "$t/auth-prompt.js" > "$t/shell.log" 2>&1 || true
[ -z "$shots" ] || { mkdir -p "$shots" && cp "$t"/shots/*.png "$shots/" 2>/dev/null || true; }
grep '^TEST' "$t/shell.log" || true
if grep -q '^TEST ALL PASSED' "$t/shell.log"; then
	exit 0
fi
grep -A8 'JS ERROR\|Script failed' "$t/shell.log" || tail -30 "$t/shell.log"
exit 1
