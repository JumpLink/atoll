#!/bin/sh
# avatar.sh TEST STANDIN: test-avatar (ns-avatar.c), its accounts part against the stand-in AccountsService
# (standin.py accounts) on a D-Bus of the test's own, named to the test as its system bus. Nothing of the machine's
# AccountsService or system bus is touched. Without dbus-daemon, gdbus or python3-gi only the accounts part is
# skipped.
set -u
TEST=$1
STANDIN=$2
T=$(mktemp -d "${TMPDIR:-/tmp}/ns-avatar.XXXXXX") && [ -d "$T" ] || { echo "avatar: no directory of its own"; exit 1; }
PIDS=
trap 'for p in $PIDS; do kill "$p" 2> /dev/null || true; done; rm -rf -- "${T:?}"' EXIT
if ! command -v dbus-daemon > /dev/null || ! command -v gdbus > /dev/null ||
	! python3 -I -c 'from gi.repository import Gio' 2> /dev/null; then
	echo "avatar: no dbus-daemon, gdbus or python3-gi: the accounts part is skipped"
	GIO_USE_VFS=local TMPDIR=$T "$TEST"
	exit $?
fi
cat > "$T/bus.conf" << EOC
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
EOC
mkdir -p "$T/home" "$T/icons" "$T/tmp"
dbus-daemon --config-file="$T/bus.conf" --nofork --nopidfile > "$T/bus.log" 2>&1 &
PIDS="$PIDS $!"
for _ in $(seq 100); do [ -S "$T/bus" ] && break; sleep 0.1; done
ADDRESS=unix:path=$T/bus
python3 -I "$STANDIN" "$ADDRESS" "accounts:icons=$T/icons,home=$T/home,user=user" > "$T/standin.log" 2>&1 &
PIDS="$PIDS $!"
gdbus wait --address "$ADDRESS" --timeout 120 org.freedesktop.Accounts ||
	{ echo "avatar: the stand-in did not start"; cat "$T/standin.log"; exit 1; }
GIO_USE_VFS=local DBUS_SYSTEM_BUS_ADDRESS=$ADDRESS DBUS_SESSION_BUS_ADDRESS=$ADDRESS NS_TEST_STANDIN=1 \
	NS_TEST_HOME=$T/home NS_TEST_ICONS=$T/icons TMPDIR=$T/tmp "$TEST"
STATUS=$?
[ $STATUS = 0 ] || { echo "the stand-in's log:"; cat "$T/standin.log"; }
exit $STATUS
