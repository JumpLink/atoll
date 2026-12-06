#!/bin/sh
# session-mode.sh [SHELL [VIBEOS_EXTENSION]]: atoll-session's files, and GNOME Shell in their atoll mode.
# On a phone: session-mode.sh /opt/gnome-mobile/bin/gnome-shell /usr/share/gnome-shell/extensions/shell@vibeos, with
# GSETTINGS_SCHEMA_DIR=/opt/gnome-mobile/share/glib-2.0/schemas as the drop-in gives it.
#
# The files: the session the display manager offers starts gnome-session's atoll session, whose target needs the shell
# in the atoll mode, and the shell's drop-in runs GNOME Shell Mobile for that mode only.
# The shell: a headless GNOME Shell of the test's own (SHELL, gnome-shell by default) with --mode=atoll, the mode file
# and shell@atoll as atoll-session and gnome-shell-extension-atoll install them, and VibeOS's extension
# (VIBEOS_EXTENSION, the tree's extension/ by default) installed next to it as shell@vibeos, as on the phone.
# GNOME's standalone keyring prompter (a stand-in) owns its name on the session bus before the shell starts, as on the
# 6T after the automatic login. session-mode.js, its automation script, checks that the session starts on the lock
# screen, that the shell's own prompter, off, has the name then, that the mode enables
# shell@atoll, that shell@vibeos stays off (both register the same GObject types), and that after an unlock shell@atoll
# runs VibeOS's modules.
#
# Everything the shell uses is the test's own (a session bus and a system bus with a stand-in for GDM, the runtime directory, HOME and
# XDG directories in a temporary directory, settings in memory): it never touches a session that is running.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
pkg=$here/..
shell=${1:-gnome-shell}
vibeos=$(cd "${2:-$pkg/../extension}" && pwd)
FAILS=0
ok() { echo "  ok: $*"; }
fail() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }
key() { sed -n "s/^$2=//p" "$1" | head -n 1; }

echo "the session's files:"
s=$pkg/session
[ "$(key "$s/atoll.desktop" Exec)" = "/usr/bin/gnome-session --session=atoll" ] &&
	ok "atoll.desktop starts gnome-session's atoll session" || fail "atoll.desktop: Exec $(key "$s/atoll.desktop" Exec)"
[ "$(key "$s/atoll.session" Name)" = Atoll ] && ok "atoll.session" || fail "atoll.session has no Name=Atoll"
grep -qx 'Requires=org.gnome.Shell@atoll.service' "$s/atoll.session.conf" &&
	ok "the session's target needs the shell in the atoll mode" || fail "atoll.session.conf does not need org.gnome.Shell@atoll"
grep -q 'vibeos' "$s/atoll.session.conf" && fail "atoll.session.conf names vibeos" || ok "atoll.session.conf names no vibeos"
[ "$(grep '^ExecStart=' "$s/50-mobile.conf" | tr '\n' ' ')" = "ExecStart= ExecStart=/opt/gnome-mobile/bin/gnome-shell --mode=%i " ] &&
	ok "the drop-in runs GNOME Shell Mobile in the unit's mode" || fail "50-mobile.conf: $(grep '^ExecStart' "$s/50-mobile.conf")"
python3 -c 'import json,sys; m=json.load(open(sys.argv[1])); sys.exit(m != {"parentMode": "user", "enabledExtensions": ["shell@atoll"], "lockedStartup": True})' \
	"$s/atoll.json" && ok "atoll.json: the user mode with shell@atoll, starting locked" || fail "atoll.json: $(tr -d '\n ' < "$s/atoll.json")"
for l in debian/atoll-session.install debian/gnome-shell-extension-atoll.install; do
	[ -f "$pkg/$l" ] && ok "$l" || fail "no $l"
done
grep -q 'org.gnome.Shell@atoll.service.d' "$pkg/debian/atoll-session.install" &&
	! grep -q 'org.gnome.Shell@.service.d\|org.gnome.Shell@vibeos' "$pkg/debian/atoll-session.install" &&
	ok "the drop-in goes to org.gnome.Shell@atoll only" || fail "atoll-session.install: the drop-in's directory"

command -v "$shell" >/dev/null || { echo "no $shell"; exit 1; }
# GNOME Shell has a lock screen only on a systemd system (LoginManager.canLock()); in a container: mkdir it
[ -d /run/systemd/seats ] || { echo "no /run/systemd/seats: GNOME Shell would have no lock screen to start on"; exit 1; }
echo "$("$shell" --version) in the atoll mode:"
t=$(mktemp -d) || exit 1
bus=
gdm=
trap 'set +e; [ -z "$gdm" ] || kill "$gdm" 2>/dev/null; [ -z "$bus" ] || kill "$bus" 2>/dev/null; rm -rf "${t:?}"' EXIT
mkdir "$t/home" "$t/data" "$t/config" "$t/cache" "$t/schemas"
mkdir -p "$t/share/gnome-shell/modes" "$t/share/gnome-shell/extensions"
mkdir -m 700 "$t/run"
cp "$s/atoll.json" "$t/share/gnome-shell/modes/"
cp -r "$pkg/shell-atoll" "$t/share/gnome-shell/extensions/shell@atoll"
cp -r "$vibeos" "$t/share/gnome-shell/extensions/shell@vibeos"
# VibeOS's modules read libvibeos's settings (vibeos.Interface, vibeos.Shell)
[ -d "$vibeos/../libvibeos/data" ] && cp "$vibeos"/../libvibeos/data/*.gschema.xml "$t/schemas/" 2>/dev/null || true
glib-compile-schemas "$t/schemas"
cp "$here/session-mode.js" "$here/session-mode-gdm.js" "$here/session-mode-prompter.js" "$t/"
# GNOME's standalone keyring prompter, already on the session bus when the shell starts (session-mode-prompter.js): a
# process named gcr-prompter, which is the only one the extension may end
mkdir "$t/bin"
ln -s "$(readlink -f "$(command -v gjs)")" "$t/bin/gcr-prompter"
cat > "$t/start.sh" <<EOF
"$t/bin/gcr-prompter" -m "$t/session-mode-prompter.js" > "$t/prompter.log" 2>&1 &
i=0
until grep -q ready "$t/prompter.log"; do
	i=\$((i + 1))
	[ \$i -lt 300 ] || { echo "session-mode: no prompter stand-in" >&2; exit 1; }
	sleep 0.1
done
exec "\$@"
EOF
dbus-daemon --session --address="unix:path=$t/run/system_bus" --nofork --nopidfile > /dev/null 2>&1 &
bus=$!
i=0
until [ -S "$t/run/system_bus" ]; do
	i=$((i + 1))
	[ $i -lt 300 ] || { echo "session-mode: no system bus" >&2; exit 1; }
	sleep 0.1
done
DBUS_SYSTEM_BUS_ADDRESS="unix:path=$t/run/system_bus" gjs -m "$t/session-mode-gdm.js" > "$t/gdm.log" 2>&1 &
gdm=$!
i=0
until grep -q ready "$t/gdm.log"; do
	i=$((i + 1))
	[ $i -lt 300 ] && kill -0 "$gdm" 2>/dev/null || { echo "session-mode: no GDM stand-in: $(cat "$t/gdm.log")" >&2; exit 1; }
	sleep 0.1
done
env -i PATH=/usr/bin:/bin HOME="$t/home" XDG_RUNTIME_DIR="$t/run" XDG_DATA_HOME="$t/data" \
	XDG_CONFIG_HOME="$t/config" XDG_CACHE_HOME="$t/cache" XDG_DATA_DIRS="$t/share:/usr/local/share:/usr/share" \
	GSETTINGS_BACKEND=memory GSETTINGS_SCHEMA_DIR="$t/schemas${GSETTINGS_SCHEMA_DIR:+:$GSETTINGS_SCHEMA_DIR}" \
	LANG=C.UTF-8 NO_AT_BRIDGE=1 GTK_A11Y=none GIO_USE_VFS=local \
	DBUS_SYSTEM_BUS_ADDRESS="unix:path=$t/run/system_bus" \
	dbus-run-session -- sh "$t/start.sh" timeout -k 10 600 "$shell" --headless --wayland --no-x11 --mode=atoll \
	--virtual-monitor 1080x2340 --automation-script "$t/session-mode.js" > "$t/shell.log" 2>&1 || true
i=0
while mountpoint -q "$t/run/doc" 2>/dev/null && [ $i -lt 50 ]; do
	sleep 0.2
	i=$((i + 1))
done
# console.log's lines carry GLib's prefix ("GNOME Shell-Message: <time>: ")
sed -n 's/.*: TEST /  /p' "$t/shell.log"
sed -n 's/.*\(Atoll: .*\)/  LOG \1/p' "$t/shell.log" | head -5
grep -q ': TEST ALL PASSED$' "$t/shell.log" || {
	grep -A8 'JS ERROR\|Script failed' "$t/shell.log" || tail -30 "$t/shell.log"
	FAILS=$((FAILS + 1))
}
[ $FAILS -eq 0 ] && echo "all ok" || echo "$FAILS failed"
exit $FAILS
