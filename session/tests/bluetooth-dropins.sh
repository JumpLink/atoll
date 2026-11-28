#!/bin/sh
# The Bluetooth drop-ins (systemd-system/, systemd-user/) on a made-up system with this machine's BlueZ in it:
# check-bluetooth.py passes with them, and fails without them, with a later drop-in of /etc that starts bluetoothd
# or obexd its own way, and with a plugin's name misspelt (which the daemons themselves would skip without a word).
# Then this machine's obexd, run with the drop-in's own command on a bus of its own for a moment, loads Object Push
# and no other server. $1: the session project's source directory. Skipped (77) without BlueZ (bluetoothd and obexd)
# or systemd-analyze on this machine.
set -u
src=$1
bd=/usr/libexec/bluetooth/bluetoothd
ob=/usr/libexec/bluetooth/obexd
for p in "$bd" /usr/lib/systemd/system/bluetooth.service "$ob" /usr/lib/systemd/user/obex.service \
	/usr/share/dbus-1/services/org.bluez.obex.service; do
	[ -e "$p" ] || { echo "skipped: no $p here"; exit 77; }
done
command -v systemd-analyze > /dev/null || { echo "skipped: no systemd-analyze"; exit 77; }
command -v python3 > /dev/null || { echo "skipped: no python3"; exit 77; }
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
fail=0

# a system at $t/$1: this machine's units and daemons, the drop-ins of $src as the package installs them
make_root() {
	r=$t/$1
	mkdir -p "$r/usr/lib/systemd/system" "$r/usr/lib/systemd/user" "$r/usr/libexec/bluetooth" \
		"$r/usr/share/dbus-1/services"
	cp /usr/lib/systemd/system/bluetooth.service "$r/usr/lib/systemd/system/"
	cp /usr/lib/systemd/user/obex.service "$r/usr/lib/systemd/user/"
	cp /usr/share/dbus-1/services/org.bluez.obex.service "$r/usr/share/dbus-1/services/"
	ln -s "$bd" "$r/usr/libexec/bluetooth/bluetoothd"
	ln -s "$ob" "$r/usr/libexec/bluetooth/obexd"
	[ "${2:-}" = bare ] && return
	cp -r "$src/systemd-system/bluetooth.service.d" "$r/usr/lib/systemd/system/"
	cp -r "$src/systemd-user/obex.service.d" "$r/usr/lib/systemd/user/"
}
expect() {	# NAME WANTED-RC
	python3 -I "$src/check-bluetooth.py" "$t/$1" > "$t/$1.out" 2>&1
	rc=$?
	if [ "$rc" = "$2" ]; then
		echo "ok: $1 (check-bluetooth.py exit $rc)"
	else
		echo "FAIL: $1: check-bluetooth.py exit $rc, not $2"; sed 's/^/    /' "$t/$1.out"; fail=1
	fi
}

make_root ours
expect ours 0
for p in autopair network; do
	grep -q "^ok: $p off" "$t/ours.out" || grep -q "^ok: $p: not in this" "$t/ours.out" ||
		{ echo "FAIL: ours: $p not checked"; fail=1; }
done
grep -q '^ok: obexd loads ' "$t/ours.out" || { echo "FAIL: ours: obexd's plugins not checked"; fail=1; }

make_root bare bare
expect bare 1

make_root overridden
mkdir -p "$t/overridden/etc/systemd/system/bluetooth.service.d"
printf '[Service]\nExecStart=\nExecStart=%s -E\n' "$bd" \
	> "$t/overridden/etc/systemd/system/bluetooth.service.d/60-mine.conf"
expect overridden 1

make_root misspelt
sed -i 's/-P autopair/-P autopiar/' "$t/misspelt/usr/lib/systemd/system/bluetooth.service.d/50-vibeos.conf"
expect misspelt 1

make_root obex-overridden
mkdir -p "$t/obex-overridden/etc/systemd/user/obex.service.d"
printf '[Service]\nExecStart=\nExecStart=%s\n' "$ob" \
	> "$t/obex-overridden/etc/systemd/user/obex.service.d/60-mine.conf"
expect obex-overridden 1

make_root obex-misspelt
sed -i 's/,opp$/,op/' "$t/obex-misspelt/usr/lib/systemd/user/obex.service.d/50-vibeos.conf"
expect obex-misspelt 1

# the drop-in's own command, this machine's obexd: the server plugins it loads (its debug output's "Plugin X loaded")
if command -v dbus-run-session > /dev/null; then
	cmd=$(sed -n 's/^ExecStart=\(..*\)$/\1/p' "$src/systemd-user/obex.service.d/50-vibeos.conf" | tail -n 1)
	mkdir -p "$t/home" && mkdir -m 700 "$t/run"
	# its bus is also the system bus it sees: its bluetooth plugin (the transport) loads only with a system bus to
	# connect to, which a build chroot does not have, and a machine's real one would get its OPP profile registered
	# with that machine's bluetoothd
	# shellcheck disable=SC2016,SC2086 # the inner shell expands $DBUS_SESSION_BUS_ADDRESS; $cmd: the command's words,
	# as systemd splits them (no quoting in it)
	env -i PATH=/usr/bin:/bin HOME="$t/home" XDG_RUNTIME_DIR="$t/run" XDG_CACHE_HOME="$t/home/.cache" \
		dbus-run-session -- sh -c 'DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS exec timeout 3 "$@" -n -d' sh $cmd \
		> "$t/obexd.log" 2>&1
	loaded=$(sed -n 's/.*Plugin \([a-z0-9_-]*\) loaded.*/\1/p' "$t/obexd.log" | sort | tr '\n' ' ')
	if [ "$loaded" = "bluetooth filesystem opp " ]; then
		echo "ok: obexd, as the drop-in starts it, loads: $loaded"
	else
		echo "FAIL: obexd, as the drop-in starts it, loads: ${loaded:-nothing}"; tail -5 "$t/obexd.log"; fail=1
	fi
else
	echo "note: no dbus-run-session: obexd not run"
fi

exit $fail
