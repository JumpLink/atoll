#!/bin/sh
# keyboard-extra-row.sh SOURCE_DIR [SHELL [MONITOR [SCALE]]]: the keyboard's extra keys in a terminal's field, against
# a plain field, under turns of the screen (keyboard-extra-row.js), in a headless GNOME Shell of the test's own: SHELL,
# the VibeOS shell's gnome-shell (default gnome-shell on the PATH; it must be the mobile one, /opt/gnome-mobile/bin/
# gnome-shell with GSETTINGS_SCHEMA_DIR=/opt/gnome-mobile/share/glib-2.0/schemas on a VibeOS phone), on a virtual
# monitor of MONITOR (default 1080x2280) at SCALE (default 3, a phone; 1600x2560 at 2 is a tablet). OSK_ONLY=S|F|K|A|R
# runs one part, OSK_REPEAT the times F repeats (default 20), TEST_SLOW makes every wait that many times longer (an
# emulated shell under load).
#
# Not run by meson: it starts a whole shell, and needs gjs with GTK 4 and dbus-daemon. Everything it runs is its own:
# a session bus and a stand-in system bus, the runtime directory, HOME and XDG directories in a temporary directory
# (the keyboard's learnt words among them: what the test types is learnt nowhere else), settings in memory, and the
# test app's desktop file. It never touches a session that is running. GSETTINGS_SCHEMA_DIR, GI_TYPELIB_PATH and
# LD_LIBRARY_PATH are passed on. GTK asks no portal (none answers on the test's bus, and GTK waits for one).
set -eu
src=$(cd "$1" && pwd)
shell=${2:-gnome-shell}
monitor=${3:-1080x2280}
scale=${4:-3}
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
bus=
# (set +e: a kill or rm failing here must not turn a pass into a failure)
trap 'set +e; [ -z "$bus" ] || kill "$bus" 2>/dev/null; rm -rf "${t:?}"' EXIT
mkdir "$t/schemas" "$t/home" "$t/data" "$t/data/applications" "$t/config" "$t/cache"
mkdir -m 700 "$t/run"
cp -a "$src" "$t/ext"
cp "$here/keyboard-extra-row.js" "$here/keyboard-extra-row-client.js" "$here/keyboard-standin.js" "$t/"
cp "$src/../vibeos-launcher/data/vibeos.Shell.gschema.xml" "$t/schemas/"
glib-compile-schemas "$t/schemas"
cat > "$t/data/applications/test.vibeos.KeyboardRow.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=Keyboard Row
Exec=gjs -m $t/keyboard-extra-row-client.js test.vibeos.KeyboardRow
DESKTOP
dbus-daemon --session --address="unix:path=$t/run/system_bus" --nofork --nopidfile >/dev/null 2>&1 &
bus=$!
sleep 0.5
env -i PATH=/usr/bin:/bin HOME="$t/home" XDG_RUNTIME_DIR="$t/run" XDG_DATA_HOME="$t/data" \
	XDG_CONFIG_HOME="$t/config" XDG_CACHE_HOME="$t/cache" XDG_DATA_DIRS=/usr/local/share:/usr/share \
	GSETTINGS_BACKEND=memory GSETTINGS_SCHEMA_DIR="$t/schemas${GSETTINGS_SCHEMA_DIR:+:$GSETTINGS_SCHEMA_DIR}" \
	${GI_TYPELIB_PATH:+GI_TYPELIB_PATH="$GI_TYPELIB_PATH"} ${LD_LIBRARY_PATH:+LD_LIBRARY_PATH="$LD_LIBRARY_PATH"} \
	LANG=C.UTF-8 NO_AT_BRIDGE=1 GIO_USE_VFS=local GDK_DEBUG=no-portals OSK_MONITOR="$monitor" OSK_SCALE="$scale" \
	${OSK_ONLY:+OSK_ONLY="$OSK_ONLY"} ${OSK_REPEAT:+OSK_REPEAT="$OSK_REPEAT"} ${TEST_SLOW:+TEST_SLOW="$TEST_SLOW"} \
	DBUS_SYSTEM_BUS_ADDRESS="unix:path=$t/run/system_bus" \
	dbus-run-session -- timeout -k 10 3600 "$shell" --headless --wayland --no-x11 --virtual-monitor "$monitor" \
	--automation-script "$t/keyboard-extra-row.js" > "$t/shell.log" 2>&1 || true
grep '^TEST' "$t/shell.log" || true
[ -z "${ROW_LOG:-}" ] || cp "$t/shell.log" "$ROW_LOG"
if grep -q '^TEST ALL PASSED' "$t/shell.log"; then
	exit 0
fi
grep -A8 'JS ERROR\|Script failed' "$t/shell.log" || tail -20 "$t/shell.log"
exit 1
