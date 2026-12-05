#!/bin/sh
# vibeos-wait-session-end against stand-ins for systemctl (the system's, and each user's manager), setpriv and id:
# nothing to wait for at boot or with the sessions over; a session still ending (its shell stopping, then the user's
# D-Bus restarted) is waited for until it has ended, through every step; an unrelated job is not; a manager without
# its private socket is left out; a session that never ends is given up on after the limit; and each user's manager
# is asked as that user, never as root.
# $1: the session project's source directory, $2: the build directory (absolute), where the test makes its own
# directory. Every path the test writes or removes is under that directory, and nothing runs without it: on 11-30 a
# version that took mktemp's directory from TMPDIR, and went on when mktemp failed, emptied the desk's /run of every
# file its user could remove (rm -rf "$t/run"/* with $t empty).
set -eu
src=${1:?source directory}
build=${2:?build directory}
case $build in /?*) [ -d "$build" ] || { echo "wait-session-end: no build directory $build" >&2; exit 1; } ;;
*) echo "wait-session-end: the build directory must be absolute" >&2; exit 1 ;;
esac
t=$(mktemp -d "$build/wait-session-end.XXXXXX")
case $t in "$build"/wait-session-end.??????) ;; *) echo "wait-session-end: no directory of its own ($t)" >&2; exit 1 ;; esac
[ -d "$t" ] && [ -O "$t" ] && [ -z "$(ls -A -- "$t")" ] || { echo "wait-session-end: $t is not new" >&2; exit 1; }
trap 'rm -rf -- "${t:?}"' EXIT
mkdir -- "${t:?}/bin" "${t:?}/run" "${t:?}/users"
cat > "${t:?}/bin/systemctl" << 'MOCK'
#!/bin/sh
# the system's: list-units 'user@*.service' -> $T/managers. A user's (--user, XDG_RUNTIME_DIR names the user):
# "show -p ActiveState --value UNIT" and "list-jobs" from $T/users/UID/STEP/ (states/UNIT, jobs), STEP the line of
# $T/users/UID/steps that this look is at: each list-jobs is one look, and after the last line it is all over
if [ "$1" != --user ]; then
	[ "$1" = list-units ] && cat "${T:?}/managers" 2> /dev/null
	exit 0
fi
shift
u=${T:?}/users/${XDG_RUNTIME_DIR##*/}
n=$(cat "$u/looks" 2> /dev/null || echo 0)
step=$(sed -n "$((n + 1))p" "$u/steps" 2> /dev/null)
case $1 in
show)
	[ -n "$step" ] && cat "$u/$step/states/$5" 2> /dev/null || echo inactive ;;
list-jobs)
	echo $((n + 1)) > "$u/looks"
	[ -z "$step" ] || cat "$u/$step/jobs" 2> /dev/null ;;
esac
MOCK
cat > "${t:?}/bin/setpriv" << 'MOCK'
#!/bin/sh
# records who it would run as, then runs the rest (env -i VAR=VALUE... systemctl ARGS) with the stand-in systemctl
echo "$*" >> "${T:?}/setpriv"
while [ $# -gt 0 ] && [ "$1" != env ]; do shift; done
shift
[ "$1" = -i ] && shift
while [ $# -gt 0 ]; do
	case $1 in *=*) export "${1?}"; shift ;; *) break ;; esac
done
shift
exec "${T:?}/bin/systemctl" "$@"
MOCK
printf '#!/bin/sh\necho 1000\n' > "${t:?}/bin/id"
chmod +x "${t:?}/bin/systemctl" "${t:?}/bin/setpriv" "${t:?}/bin/id"

# user UID's manager runs, with a private socket (a real one: the script tests -S; bound by its name in its directory,
# as a long TMPDIR would not fit a socket's path)
manager() {
	echo "user@$1.service loaded active running User Manager for UID $1" >> "${t:?}/managers"
	mkdir -p -- "${t:?}/run/$1/systemd" "${t:?}/users/$1"
	(cd "${t:?}/run/$1/systemd" && python3 -I -c 'import socket; socket.socket(socket.AF_UNIX).bind("private")')
}
# step NAME of user UID: "UNIT=STATE" (states) and "job UNIT TYPE" (jobs) arguments
step() {
	uid=$1 name=$2
	shift 2
	mkdir -p -- "${t:?}/users/$uid/$name/states"
	: > "${t:?}/users/$uid/$name/jobs"
	for a in "$@"; do
		case $a in
		job\ *) set -- $a; echo "$((${#name} + 7)) $2 $3 running" >> "${t:?}/users/$uid/$name/jobs" ;;
		*=*) echo "${a#*=}" > "${t:?}/users/$uid/$name/states/${a%%=*}" ;;
		esac
	done
}
# no glob on a path built from a variable: the directories go whole and come back empty
reset() {
	rm -rf -- "${t:?}/managers" "${t:?}/setpriv" "${t:?}/users" "${t:?}/run"
	mkdir -- "${t:?}/users" "${t:?}/run"
}
run() {
	start=$(date +%s)
	out=$(env T="${t:?}" PATH="${t:?}/bin:$PATH" VIBEOS_RUNTIME_DIRS="${t:?}/run" VIBEOS_SESSION_END_WAIT=${limit:-30} \
		VIBEOS_SESSION_END_STEP=0.05 sh "$src/vibeos-wait-session-end")
	took=$(($(date +%s) - start))
}
# the "at once" and "after 2 s" checks allow this many seconds more: 0, and 10 under emulation (VIBEOS_TEST_EMULATED:
# the arm64 package build under qemu-user, where starting the helper's few processes alone can take a second, and
# took 5 s on a loaded desk with four tests at once, 12-05). Waiting wrongly takes the 30 s limit: still told apart
slack=0
[ -z "${VIBEOS_TEST_EMULATED:-}" ] || slack=10
fail=0
check() {
	if [ "$1" = ok ]; then echo "ok - $2"; else echo "not ok - $2"; fail=1; fi
}

# boot: no user manager
reset
run
[ -z "$out" ] && [ "$took" -le $((1 + slack)) ] && r=ok || r=bad
check $r "no user manager: at once, nothing said ($out)"

# a session that has ended, and an unrelated job
reset
manager 1000
echo s > "${t:?}/users/1000/steps"
step 1000 s "job tracker-miner-fs-3.service start"
run
[ -z "$out" ] && [ "$took" -le $((1 + slack)) ] && r=ok || r=bad
check $r "the session over, an unrelated job queued: at once, nothing said ($out)"

# what the S20 went through (11-30): the shell stopping, the manager's stop job, restart-dbus running, the user's
# D-Bus stopping, then nothing
reset
manager 1000
printf '%s\n' shell shell manager restart dbus > "${t:?}/users/1000/steps"
step 1000 shell graphical-session-pre.target=deactivating "job org.gnome.Shell@vibeos.service stop" \
	"job gnome-session-manager@vibeos.service stop"
step 1000 manager graphical-session-pre.target=deactivating "job gnome-session-manager@vibeos.service stop"
step 1000 restart gnome-session-restart-dbus.service=active
step 1000 dbus "job dbus.service stop"
run
looks=$(cat "${t:?}/users/1000/looks")
[ "$looks" = 6 ] && r=ok || r=bad
check $r "a session ending: waited through its 5 steps (the user's D-Bus stopping last), the 6th look clean ($looks)"
want="user 1000: graphical-session-pre.target(deactivating) org.gnome.Shell@vibeos.service(stop)"
want="$want gnome-session-manager@vibeos.service(stop)"
echo "$out" | grep -q -x "waited [0-9]* s for the last sessions to end, which were at: $want" && r=ok || r=bad
check $r "it says what it found ending ($out)"
grep -q -- "--reuid=1000 --regid=1000 --clear-groups env -i" "${t:?}/setpriv" && ! grep -q -- "--reuid=0" "${t:?}/setpriv" &&
	r=ok || r=bad
check $r "the user's manager is asked as that user"

# a manager without its private socket (gone, or not up yet): left out
reset
manager 1000
rm -- "${t:?}/run/1000/systemd/private"
echo s > "${t:?}/users/1000/steps"
step 1000 s graphical-session.target=active
run
[ -z "$out" ] && [ ! -e "${t:?}/setpriv" ] && r=ok || r=bad
check $r "no private socket: not asked ($out)"

# two users: the greeter's session over, the user's still ending for 3 looks
reset
manager 1000
manager 60578
printf '%s\n' a a a > "${t:?}/users/1000/steps"
step 1000 a graphical-session.target=deactivating
run
echo "$out" | grep -q "at: user 1000: graphical-session.target(deactivating)$" &&
	! echo "$out" | grep -q "user 60578" && r=ok || r=bad
check $r "two users: only the one still ending is named ($out)"

# a session that never ends: given up on after the limit, and GDM starts
reset
manager 1000
yes s | head -n 10000 > "${t:?}/users/1000/steps"
step 1000 s graphical-session.target=active
limit=2 run
echo "$out" | grep -q "not ended after 2 s, GDM starts anyway: user 1000: graphical-session.target(active)" &&
	[ "$took" -ge 2 ] && [ "$took" -le $((4 + slack)) ] && r=ok || r=bad
check $r "never ends: given up after 2 s ($took s: $out)"

exit $fail
