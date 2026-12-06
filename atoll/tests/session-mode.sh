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
# Everything the shell uses is the test's own (headless-shell.sh): it never touches a session that is running.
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

echo "$("$shell" --version 2>/dev/null || echo "no $shell") in the atoll mode:"
. "$here/headless-shell.sh"
shell_setup
cp "$here/session-mode-prompter.js" "$t/"
# GNOME's standalone keyring prompter, already on the session bus when the shell starts (session-mode-prompter.js): a
# process named gcr-prompter, which is the only one the extension may end
ln -s "$(readlink -f "$(command -v gjs)")" "$t/bin/gcr-prompter"
shell_run "$here/session-mode.js" "$(cat <<EOF
"$t/bin/gcr-prompter" -m "$t/session-mode-prompter.js" > "$t/prompter.log" 2>&1 &
i=0
until grep -q ready "$t/prompter.log"; do
	i=\$((i + 1))
	[ \$i -lt 300 ] || { echo "session-mode: no prompter stand-in" >&2; exit 1; }
	sleep 0.1
done
EOF
)"
shell_report
[ $FAILS -eq 0 ] && echo "all ok" || echo "$FAILS failed"
exit $FAILS
