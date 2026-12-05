#!/bin/sh
# idle-inhibit-shell.sh SOURCE_DIR [SHELL] [WxH] [LOGDIR]: the apps' idle inhibitors as the screen's timeout counts them
# (idleinhibit.js) in a headless GNOME Shell of the test's own (idle-inhibit-shell.js, its automation script, says what
# is checked), with real windows of GTK 4 apps of the test's (idle-inhibit-app.js, known to the shell by desktop files
# of the test's), a stand-in gnome-session; the Video Player's idle inhibitor goes through mutter. SHELL as in
# auth-prompt.sh; WxH the phone's 1080x2280 by default; the shell's log is copied to LOGDIR when given.
#
# Not run by meson: it starts a whole shell. Everything it runs is its own (a session bus and a stand-in system bus,
# the runtime directory, HOME and XDG directories in a temporary directory, settings in memory): it never touches a
# session that is running.
set -eu
src=$(cd "$1" && pwd)
shell=${2:-gnome-shell}
size=${3:-1080x2280}
logdir=${4:-}
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d) || exit 1
bus=
trap 'set +e; [ -z "$bus" ] || kill "$bus" 2>/dev/null; rm -rf "${t:?}"' EXIT
mkdir "$t/home" "$t/data" "$t/config" "$t/cache" "$t/share" "$t/share/applications"
mkdir -m 700 "$t/run"
cp -a "$src" "$t/ext"
cp "$here/idle-inhibit-shell.js" "$here/idle-inhibit-app.js" "$t/"
for app in vibeos.RigNotes:Notes vibeos.RigGame:Game vibeos.Video:Video; do
	printf '[Desktop Entry]\nType=Application\nName=%s\nExec=true\n' "${app#*:}" > "$t/share/applications/${app%%:*}.desktop"
done
# a system bus of the test's own, empty (the shell asks it for logind, the accounts and more, and goes on without them)
dbus-daemon --session --address="unix:path=$t/run/system_bus" --nofork --nopidfile > /dev/null 2>&1 &
bus=$!
i=0
until [ -S "$t/run/system_bus" ]; do
	i=$((i + 1))
	[ $i -lt 300 ] || { echo "idle-inhibit-shell: no system bus" >&2; exit 1; }
	sleep 0.1
done
# GDK_DEBUG=no-portals: GTK asks no portal (xdg-desktop-portal, which the private bus would start); its idle inhibitor
# is a Wayland one all the same
env -i PATH=/usr/bin:/bin HOME="$t/home" XDG_RUNTIME_DIR="$t/run" XDG_DATA_HOME="$t/data" \
	XDG_CONFIG_HOME="$t/config" XDG_CACHE_HOME="$t/cache" XDG_DATA_DIRS="$t/share:/usr/local/share:/usr/share" \
	GSETTINGS_BACKEND=memory ${GSETTINGS_SCHEMA_DIR:+GSETTINGS_SCHEMA_DIR="$GSETTINGS_SCHEMA_DIR"} \
	${GI_TYPELIB_PATH:+GI_TYPELIB_PATH="$GI_TYPELIB_PATH"} ${LD_LIBRARY_PATH:+LD_LIBRARY_PATH="$LD_LIBRARY_PATH"} \
	${VIBEOS_TEST_EMULATED:+VIBEOS_TEST_EMULATED=1} ${LP_NUM_THREADS:+LP_NUM_THREADS="$LP_NUM_THREADS"} \
	LANG=C.UTF-8 NO_AT_BRIDGE=1 GTK_A11Y=none GIO_USE_VFS=local GDK_DEBUG=no-portals GDK_BACKEND=wayland \
	DBUS_SYSTEM_BUS_ADDRESS="unix:path=$t/run/system_bus" \
	dbus-run-session -- timeout -k 10 600 "$shell" --headless --wayland --no-x11 --virtual-monitor "$size" \
	--automation-script "$t/idle-inhibit-shell.js" > "$t/shell.log" 2>&1 || true
# what the private bus started can outlive it for a moment: xdg-document-portal's mount on the runtime directory's
# doc goes with it (removing the directory before that fails)
i=0
while mountpoint -q "$t/run/doc" && [ $i -lt 50 ]; do
	sleep 0.2
	i=$((i + 1))
done
[ -z "$logdir" ] || cp "$t/shell.log" "$logdir/"
grep '^TEST' "$t/shell.log" || true
grep -E 'vibeos: (idle inhibitor|org.freedesktop.ScreenSaver|media player)' "$t/shell.log" | sed 's/^/LOG /' | head -40 || true
if grep -q '^TEST ALL PASSED' "$t/shell.log"; then
	exit 0
fi
grep -A8 'JS ERROR\|Script failed' "$t/shell.log" || tail -30 "$t/shell.log"
exit 1
