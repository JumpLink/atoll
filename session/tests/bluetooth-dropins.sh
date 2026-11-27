#!/bin/sh
# The Bluetooth drop-ins (systemd-system/, systemd-user/) on a made-up system with this machine's BlueZ in it:
# check-bluetooth.py passes with them, and fails without them, with a later drop-in of /etc that starts bluetoothd
# its own way, and with a plugin's name misspelt (which bluetoothd itself would skip without a word).
# $1: the session project's source directory. Skipped (77) without BlueZ or systemd-analyze on this machine.
set -u
src=$1
bd=/usr/libexec/bluetooth/bluetoothd
for p in "$bd" /usr/lib/systemd/system/bluetooth.service; do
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
	mkdir -p "$r/usr/lib/systemd/system" "$r/usr/libexec/bluetooth"
	cp /usr/lib/systemd/system/bluetooth.service "$r/usr/lib/systemd/system/"
	ln -s "$bd" "$r/usr/libexec/bluetooth/bluetoothd"
	[ "${2:-}" = bare ] || cp -r "$src/systemd-system/bluetooth.service.d" "$r/usr/lib/systemd/system/"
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
grep -q '^ok: autopair off' "$t/ours.out" || grep -q '^ok: autopair: not in this' "$t/ours.out" ||
	{ echo "FAIL: ours: autopair not checked"; fail=1; }

make_root bare bare
expect bare 1

make_root overridden
mkdir -p "$t/overridden/etc/systemd/system/bluetooth.service.d"
printf '[Service]\nExecStart=\nExecStart=%s -E\n' "$bd" > "$t/overridden/etc/systemd/system/bluetooth.service.d/60-mine.conf"
expect overridden 1

make_root misspelt
sed -i 's/-P autopair/-P autopiar/' "$t/misspelt/usr/lib/systemd/system/bluetooth.service.d/50-vibeos.conf"
expect misspelt 1

exit $fail
