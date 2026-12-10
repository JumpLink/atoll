#!/bin/sh
# try-session.sh [HELPER]: atoll-try-session (session/atoll-try-session), the root helper behind the shell's "Switch
# Session…" (pkexec, polkit action org.atoll.session.switch). Its own sessions directory, daemon.conf, and stand-ins
# for id, busctl, systemctl, systemd-run and logger on PATH (each writes its call to a log, busctl keeps the
# session in a file): nothing on the machine changes. Checks that it
#   - refuses a session that is not on the allow list, has no .desktop, or names a path; refuses a caller that is not root
#   - sets the session, THEN restarts GDM with --no-block (the restart ends the session pkexec ran in)
#   - with MINUTES: a timer back to the session it had, and no timer back to one it does not switch to
# and then the polkit action, and the entry for the VibeOS session (session/*.policy, session/*.desktop).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
pkg=$here/..
helper=${1:-$pkg/session/atoll-try-session}
FAILS=0
ok() { echo "  ok: $*"; }
fail() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }

t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
mkdir "$t/bin" "$t/sessions"
for s in atoll vibeos gnome gnome-classic evil; do : > "$t/sessions/$s.desktop"; done
printf '[daemon]\nAutomaticLogin=phoneuser\nAutomaticLoginEnable=true\n' > "$t/daemon.conf"
echo vibeos > "$t/session"
cat > "$t/bin/id" <<'EOS'
#!/bin/sh
if [ $# -eq 2 ]; then echo 1000; else echo "${STUB_UID:-0}"; fi
EOS
cat > "$t/bin/busctl" <<'EOS'
#!/bin/sh
echo "busctl $*" >> "$STUB_LOG"
case $1 in
get-property) printf 's "%s"\n' "$(cat "$STUB_SESSION")" ;;
call) shift 6; echo "$1" > "$STUB_SESSION" ;;
esac
EOS
for c in systemctl systemd-run logger; do
	printf '#!/bin/sh\necho "%s $*" >> "$STUB_LOG"\n' "$c" > "$t/bin/$c"
done
chmod +x "$t/bin"/*

# run [UID] ARGS...: the helper with the stand-ins; the output in $t/out, the calls in $t/log
run() {
	uid=$1
	shift
	: > "$t/log"
	env -i PATH="$t/bin:/usr/bin:/bin" STUB_UID="$uid" STUB_LOG="$t/log" STUB_SESSION="$t/session" \
		ATOLL_SESSIONS_DIR="$t/sessions" ATOLL_GDM_CONF="$t/daemon.conf" sh "$helper" "$@" > "$t/out" 2>&1
}
refused() { # WHY UID ARGS...: exit status non-zero, session unchanged, no restart
	why=$1
	shift
	before=$(cat "$t/session")
	if run "$@"; then fail "$why: accepted"; elif [ "$(cat "$t/session")" != "$before" ] || grep -q 'SetSession\|restart' "$t/log"; then
		fail "$why: refused but changed something: $(cat "$t/log")"
	else ok "$why: refused ($(head -n 1 "$t/out"))"; fi
}

echo "atoll-try-session:"
refused "not root" 1000 atoll
refused "unknown session" 0 nosuch
refused "on disk, not on the allow list" 0 gnome-classic
refused "on disk, not on the allow list (evil)" 0 evil
refused "a path" 0 ../../etc/passwd
refused "a path in the allowed name" 0 'atoll/../evil'
refused "MINUTES not a number" 0 atoll 5x
rm "$t/sessions/gnome.desktop"
refused "allowed but not installed" 0 gnome
: > "$t/sessions/gnome.desktop"

run 0 status && grep -q 'automatic login: phoneuser, session vibeos' "$t/out" &&
	ok "status names the user and the session" || fail "status: $(cat "$t/out")"
run 1000 status && ok "status needs no root" || fail "status as a user: $(cat "$t/out")"

run 0 atoll || fail "atoll: $(cat "$t/out")"
[ "$(cat "$t/session")" = atoll ] && ok "atoll: the session is set" || fail "atoll: session is $(cat "$t/session")"
grep -q 'SetSession s atoll' "$t/log" && ok "atoll: AccountsService asked for atoll" || fail "atoll: $(cat "$t/log")"
grep -qx 'systemctl --no-block restart gdm3' "$t/log" && ok "GDM restarted without waiting for it" ||
	fail "the restart is not --no-block: $(grep restart "$t/log")"
set_line=$(grep -n SetSession "$t/log" | head -n 1 | cut -d: -f1)
restart_line=$(grep -n 'restart gdm' "$t/log" | head -n 1 | cut -d: -f1)
[ -n "$set_line" ] && [ -n "$restart_line" ] && [ "$set_line" -lt "$restart_line" ] &&
	ok "the session is set before GDM restarts" || fail "order: set $set_line, restart $restart_line"
grep -q 'systemd-run' "$t/log" && fail "no MINUTES, yet a timer: $(cat "$t/log")" || ok "no MINUTES: no switch back"

echo vibeos > "$t/session"
run 0 atoll 7 || fail "atoll 7: $(cat "$t/out")"
grep -q 'systemd-run .*--on-active=7min' "$t/log" && grep -q 'atoll-try-session vibeos$' "$t/log" &&
	ok "MINUTES: a timer after 7 min that runs it again with vibeos" || fail "MINUTES: $(grep systemd-run "$t/log")"
grep -q 'systemctl stop atoll-try-session-back.timer' "$t/log" && ok "a pending switch back is cancelled first" ||
	fail "no cancel of the pending timer"

echo gnome-classic > "$t/session"
refused "MINUTES from a session it does not switch to" 0 atoll 5

echo "the polkit action:"
policy=$pkg/session/org.atoll.session.switch.policy
xmllint --noout "$policy" 2>/dev/null && ok "the policy is well-formed XML" || fail "the policy is not well-formed (or no xmllint)"
grep -q '<action id="org.atoll.session.switch">' "$policy" && ok "action org.atoll.session.switch" || fail "no action id"
grep -q 'org.freedesktop.policykit.exec.path">/usr/sbin/atoll-try-session<' "$policy" && ok "exec.path is the helper" ||
	fail "exec.path is not /usr/sbin/atoll-try-session"
grep -q '<allow_active>auth_admin_keep</allow_active>' "$policy" && grep -q '<allow_any>no</allow_any>' "$policy" &&
	grep -q '<allow_inactive>no</allow_inactive>' "$policy" && ok "active session: PIN kept; others: no" ||
	fail "defaults are not auth_admin_keep / no / no"

echo "the entry for the VibeOS session:"
d=$pkg/session/org.atoll.SwitchToAtoll.desktop
desktop-file-validate "$d" 2>/dev/null && ok "desktop-file-validate" || fail "desktop-file-validate (or not installed): $(desktop-file-validate "$d" 2>&1 | head -n 3)"
grep -qx 'Exec=pkexec /usr/sbin/atoll-try-session atoll' "$d" && ok "Exec switches to atoll" || fail "Exec: $(grep ^Exec "$d")"
# both sessions declare DesktopNames=GNOME, so OnlyShowIn cannot tell them apart: the Atoll session hides the entry by
# a NoDisplay copy in /usr/share/atoll/applications, which comes first in its XDG_DATA_DIRS
grep -q '^NoDisplay=true' "$pkg/session/atoll-applications/org.atoll.SwitchToAtoll.desktop" &&
	ok "the Atoll session's copy is NoDisplay" || fail "no NoDisplay copy"
if command -v gjs >/dev/null; then
	mkdir -p "$t/share/applications" "$t/atoll/applications"
	cp "$d" "$t/share/applications/"
	cp "$pkg/session/atoll-applications/org.atoll.SwitchToAtoll.desktop" "$t/atoll/applications/"
	# GLib finds an entry only if its Exec program exists (a build container has no polkit): a stand-in pkexec
	mkdir "$t/fakebin"
	printf '#!/bin/sh\n' > "$t/fakebin/pkexec"
	chmod +x "$t/fakebin/pkexec"
	nodisplay() { # XDG_DATA_DIRS: whether GLib finds the entry hidden
		PATH="$t/fakebin:$PATH" XDG_DATA_HOME="$t/none" XDG_DATA_DIRS=$1 gjs -c "
let D;
try { D = imports.gi.GioUnix.DesktopAppInfo; } catch (e) { D = imports.gi.Gio.DesktopAppInfo; }
const a = D.new('org.atoll.SwitchToAtoll.desktop');
print(a === null ? 'none' : a.get_nodisplay() ? 'hidden' : 'shown');"
	}
	[ "$(nodisplay "$t/share")" = shown ] && ok "VibeOS session (no Atoll directory): shown" ||
		fail "VibeOS session: $(nodisplay "$t/share")"
	[ "$(nodisplay "$t/atoll:$t/share")" = hidden ] && ok "Atoll session (/usr/share/atoll first): hidden" ||
		fail "Atoll session: $(nodisplay "$t/atoll:$t/share")"
else
	echo "  skipped: no gjs for GLib's lookup of the entry"
fi

[ $FAILS -eq 0 ] && echo "all ok" || echo "$FAILS failed"
exit $FAILS
