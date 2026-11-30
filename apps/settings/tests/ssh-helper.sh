#!/bin/sh
# ssh-helper.sh HELPER STANDIN: vibeos-ssh against a stand-in systemd (standin.py systemd) on a D-Bus of the test's own,
# named to the helper as the system bus: what it asks systemd, in which order, and where it leaves ssh.service and
# ssh.socket.
#   - on: the host keys made first when the device has none (vibeos-ssh-keygen.service; without that unit,
#     ssh-keygen -A itself), then started, and enabled only once it runs; on with SSH on already changes nothing
#   - a server that fails to start is left off and disabled (never enabled)
#   - off: both units disabled first, then stopped, the socket first
#   - no OpenSSH server: 2; not root, or not on or off: 3, and nothing asked
# The helper runs as root: in a user namespace of the test's own when the test is not root, and with /etc/ssh a tmpfs
# of the test's own in a mount namespace (no host key there; ssh-keygen -A writes there and nowhere else). Without
# dbus-daemon, gdbus, python3-gi or unshare the test is skipped (77). Nothing of the machine's systemd or system bus
# is touched.
set -u
HELPER=$1
STANDIN=$2
skip () {
	echo "ssh-helper: skipped: $*"
	exit 77
}
command -v dbus-daemon > /dev/null || skip "no dbus-daemon"
command -v gdbus > /dev/null || skip "no gdbus"
command -v unshare > /dev/null || skip "no unshare"
python3 -I -c 'from gi.repository import Gio' 2> /dev/null || skip "no python3-gi"
[ -d /etc/ssh ] || skip "no /etc/ssh to put a tmpfs over"

FAILED=
fail () {
	echo "ssh-helper: FAIL: $*"
	FAILED=1
}

if [ -z "${NS_SSH_TEST_INSIDE:-}" ]; then
	[ "$(id -u)" = 0 ] && U=-m || U=-rm
	unshare $U true 2> /dev/null || skip "unshare $U cannot make a namespace here"
	# a wrong call, as whoever runs the test: refused before anything
	"$HELPER" > /dev/null 2>&1; [ $? = 3 ] || fail "no argument: not 3"
	"$HELPER" sideways > /dev/null 2>&1; [ $? = 3 ] || fail "sideways: not 3"
	if [ "$(id -u)" != 0 ]; then
		"$HELPER" on > /dev/null 2>&1; [ $? = 3 ] || fail "on as a user: not 3"
		NS_SSH_TEST_INSIDE=1 unshare $U sh "$0" "$@" || exit $?
	else
		if command -v setpriv > /dev/null; then
			setpriv --reuid=65534 --regid=65534 --clear-groups "$HELPER" on > /dev/null 2>&1
			[ $? = 3 ] || fail "on as nobody: not 3"
		fi
		NS_SSH_TEST_INSIDE=1 unshare $U sh "$0" "$@" || exit $?
	fi
	[ -z "$FAILED" ] || exit 1
	echo "ssh-helper: ok"
	exit 0
fi

# ---- as root, in a mount namespace of the test's own ----
mount -t tmpfs -o mode=755 none /etc/ssh || skip "no tmpfs over /etc/ssh"
T=$(mktemp -d "${TMPDIR:-/tmp}/ns-ssh.XXXXXX")
PIDS=
trap 'for p in $PIDS; do kill "$p" 2> /dev/null || true; done; rm -rf "$T"' EXIT
cat > "$T/bus.conf" << EOF
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:path=$T/bus</listen>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
EOF
dbus-daemon --config-file="$T/bus.conf" --nofork --nopidfile > "$T/bus.log" 2>&1 &
PIDS="$PIDS $!"
for _ in $(seq 100); do [ -S "$T/bus" ] && break; sleep 0.1; done
ADDRESS=unix:path=$T/bus
STANDIN_PID=

# a stand-in systemd with OPTIONS (standin.py: on, no-ssh, fail, no-keygen), in place of the last one
systemd () {
	[ -z "$STANDIN_PID" ] || { kill "$STANDIN_PID"; wait "$STANDIN_PID" 2> /dev/null; }
	python3 -I "$STANDIN" "$ADDRESS" "systemd:$1" > "$T/standin.log" 2>&1 &
	STANDIN_PID=$!
	PIDS="$PIDS $!"
	gdbus wait --address "$ADDRESS" --timeout 120 org.freedesktop.systemd1 ||
		{ echo "ssh-helper: the stand-in did not start"; cat "$T/standin.log"; exit 1; }
}
test_call () {
	gdbus call --address "$ADDRESS" --dest org.freedesktop.systemd1 --object-path /org/vibeos/Test \
		--method "org.vibeos.Test.$1"
}
# what was asked since the last look, one line
asked () {
	test_call Calls | tr -d "(),[]'" | sed 's/^ *//; s/ *$//; s/  */ /g'
	test_call ClearCalls > /dev/null
}
# a unit's state as the stand-in has it: "active enabled"
state () {
	test_call Units | tr -d "{}()'," | tr ' ' '\n' | grep -A2 -x "$1:" | tail -n 2 | tr '\n' ' ' | sed 's/ $//'
}
run () {
	DBUS_SYSTEM_BUS_ADDRESS=$ADDRESS "$HELPER" "$@" 2> "$T/helper.err"
}
expect () { # what got want
	[ "$2" = "$3" ] || fail "$1: got \"$2\", want \"$3\""
}

systemd ""
run on; expect "on: status" $? 0
expect "on: asked" "$(asked)" \
	"LoadUnit ssh.service LoadUnit vibeos-ssh-keygen.service StartUnit vibeos-ssh-keygen.service StartUnit ssh.service EnableUnitFiles ssh.service Reload"
expect "on: ssh.service" "$(state ssh.service)" "active enabled"
run on; expect "on again: status" $? 0
run off; expect "off: status" $? 0
expect "off: asked" "$(asked | sed 's/^.*LoadUnit ssh.socket //')" \
	"DisableUnitFiles ssh.service ssh.socket Reload StopUnit ssh.socket StopUnit ssh.service"
expect "off: ssh.service" "$(state ssh.service)" "inactive disabled"
expect "off: ssh.socket" "$(state ssh.socket)" "inactive disabled"

# on already (a developer's phone): off turns it off
systemd on
expect "on before: ssh.service" "$(state ssh.service)" "active enabled"
run off; expect "off from on: status" $? 0
expect "off from on: ssh.service" "$(state ssh.service)" "inactive disabled"

# a server that does not start: left off and disabled
systemd fail
run on; expect "failing: status" $? 1
expect "failing: asked" "$(asked | sed 's/^.*StartUnit ssh.service/StartUnit ssh.service/')" "StartUnit ssh.service"
expect "failing: ssh.service" "$(state ssh.service)" "failed disabled"
grep -q "StartUnit ssh.service: failed" "$T/helper.err" || fail "failing: no reason on stderr ($(cat "$T/helper.err"))"

# no OpenSSH server
systemd no-ssh
run on; expect "no server, on: status" $? 2
run off; expect "no server, off: status" $? 2

# no key-making unit: ssh-keygen -A, into the test's own /etc/ssh
if [ -x /usr/bin/ssh-keygen ]; then
	systemd no-keygen
	run on; expect "ssh-keygen: status" $? 0
	[ -s /etc/ssh/ssh_host_ed25519_key ] || fail "ssh-keygen: no ed25519 host key"
	expect "ssh-keygen: asked" "$(asked)" \
		"LoadUnit ssh.service LoadUnit vibeos-ssh-keygen.service StartUnit ssh.service EnableUnitFiles ssh.service Reload"
	# the keys are there: not made again
	run off
	asked > /dev/null
	run on; expect "keys there: asked" "$(asked)" "LoadUnit ssh.service StartUnit ssh.service EnableUnitFiles ssh.service Reload"
else
	echo "ssh-helper: no ssh-keygen: the case without vibeos-ssh-keygen.service is left out"
fi

[ -z "$FAILED" ] || { echo "the stand-in's log:"; cat "$T/standin.log"; exit 1; }
exit 0
