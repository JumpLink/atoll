#!/bin/sh
# lock-fingerprint.sh SOURCE_DIR [SHELL [SHOTS]]: fingerprint unlock (fingerprint.js, keyguard.js) in a headless GNOME
# Shell of the test's own running the whole extension, against the real fprintd on libfprint's virtual device
# (virtual_device, as fprintd's own tests drive it: a socket that takes SCAN <print> for a finger) and a stand-in polkit
# (python3-dbusmock's polkitd template, enroll and verify allowed), both on the test's stand-in system bus.
# lock-fingerprint.js, the automation script, enrols a print through fprintd and goes through the lock screen's rules:
# the first unlock after the start needs the PIN, the device held only with the lock screen up and the screen on, a
# finger not recognized (said, nothing shakes), fprintd's cancel at the screen off not counted, 5 in a row lock
# fingerprint out (the bouncer says why), 30 s later it unlocks again, a match unlocks and lets the device go, 72 h
# after the PIN the PIN again. A monitor on the bus records every Claim of the device, and the script checks that each
# came from the lock screen or its own probes, none while unlocked, and that GNOME's own unlock dialog (whose GDM
# fingerprint conversation would claim it) is never made. Then Android's side sensor toast (sidefps.js): while an app
# says it sets a fingerprint up (vibeos.Shell FingerprintEnrolling) and is in front, a short press of the power key
# leaves the screen on and shows "To end setup, turn off screen" with Turn off for 3 s, and the key turns the screen
# off as ever with another app in front, after the app said it is done, and once it left the bus. Pictures go to SHOTS
# when given.
#
# FP_DRIVER=storage runs it on virtual_device_storage instead: a match-on-chip stand-in like the POCO X3's sensor
# (identify, so fprintd's duplicate check in the enrolment and identify for the verify).
#
# Needs fprintd (/usr/libexec/fprintd) with libfprint's virtual drivers and python3-dbusmock, and exits 77 (skipped)
# without them. Not run by meson: it starts a whole shell. Everything it runs is its own (the buses, the runtime
# directory, HOME and XDG directories in a temporary directory, settings in memory): it never touches a session or a
# system bus that is running, nor a real sensor. The shell runs in its user mode and the script turns the extension
# on once the shell has started, as a desk's stock GNOME Shell completes no startup in the vibeos mode (its
# lockedStartup is the phones' patch).
set -eu
src=$(cd "$1" && pwd)
shell=${2:-gnome-shell}
shots=${3:-}
here=$(cd "$(dirname "$0")" && pwd)
fprintd=${FPRINTD:-/usr/libexec/fprintd}
[ -x "$fprintd" ] || { echo "lock-fingerprint: no $fprintd: skipped"; exit 77; }
python3 -c 'import dbusmock' 2>/dev/null || { echo "lock-fingerprint: no python3-dbusmock: skipped"; exit 77; }
t=$(mktemp -d)
pids=
trap 'set +e; for p in $pids; do kill "$p" 2>/dev/null; done; rm -rf "${t:?}"' EXIT
mkdir "$t/schemas" "$t/home" "$t/data" "$t/config" "$t/cache" "$t/shots" "$t/share" "$t/share/gnome-shell" \
	"$t/share/gnome-shell/extensions" "$t/fp-state" "$t/fp-run"
mkdir -m 700 "$t/run"
ext=$t/share/gnome-shell/extensions/shell@vibeos
cp -a "$src" "$ext"
cp "$here/lock-fingerprint.js" "$here/lock-fail-closed-frames.js" "$here/lock-fail-closed-standins.js" "$t/"
cp "$here/lock-fail-closed-frames.js" "$ext/"
cp "$src/../vibeos-launcher/data/vibeos.Shell.gschema.xml" "$t/schemas/"
glib-compile-schemas "$t/schemas"
printf '#!/bin/sh\nread -r secret\n[ "$secret" = 1234 ]\n' > "$t/vibeos-auth"
chmod 755 "$t/vibeos-auth"
# the frames recorder first (its shot() and keyguard()), the PIN checked by the stand-in, the shell's own timeouts
line="import './lock-fail-closed-frames.js';" awk '!done && /^import / { print ENVIRON["line"]; done = 1 } { print }' \
	"$ext/extension.js" > "$ext/extension.js.new"
mv "$ext/extension.js.new" "$ext/extension.js"
sed -i -E "s#^const GP_AUTH = \[.*\];\$#const GP_AUTH = ['$t/vibeos-auth'];#" "$ext/secret.js"
grep -qF "const GP_AUTH = ['$t/vibeos-auth'];" "$ext/secret.js" || { echo "lock-fingerprint: GP_AUTH not set" >&2; exit 1; }
sed -i -E "s/^(export const LOCK_DEADLINE_S = ).*;\$/\\1900;/; s/^(export const EXIT_AFTER_S = ).*;\$/\\1900;/" \
	"$ext/startcover.js"
# the lock screen's screen timeout out of the way: the script puts the screen off and on itself
sed -i -E "s/^const KEYGUARD_TIMEOUT_MS = ([0-9]+);/const KEYGUARD_TIMEOUT_MS = 600000;/" "$ext/power.js"

sysbus="unix:path=$t/run/system_bus"
dbus-daemon --session --address="$sysbus" --nofork --nopidfile >/dev/null 2>&1 &
pids="$pids $!"
sleep 0.5
# polkit: fprintd's two actions allowed, as a session in front of the phone has them (allow_active)
DBUS_SYSTEM_BUS_ADDRESS=$sysbus python3 -m dbusmock --system --template polkitd > "$t/polkitd.log" 2>&1 &
pids="$pids $!"
i=0
until DBUS_SYSTEM_BUS_ADDRESS=$sysbus gdbus call --system --dest org.freedesktop.PolicyKit1 \
	--object-path /org/freedesktop/PolicyKit1/Authority --method org.freedesktop.DBus.Mock.SetAllowed \
	"['net.reactivated.fprint.device.verify', 'net.reactivated.fprint.device.enroll']" > /dev/null 2>&1; do
	i=$((i + 1)); [ $i -lt 100 ] || { echo "lock-fingerprint: no polkit stand-in" >&2; exit 1; }; sleep 0.2
done
case ${FP_DRIVER:-plain} in
plain) driver=virtual_device var=FP_VIRTUAL_DEVICE ;;
storage) driver=virtual_device_storage var=FP_VIRTUAL_DEVICE_STORAGE ;;
*) echo "lock-fingerprint: FP_DRIVER plain or storage" >&2; exit 1 ;;
esac
# every Claim on this bus, whoever sends it
dbus-monitor --address "$sysbus" "type='method_call',interface='net.reactivated.Fprint.Device',member='Claim'" \
	> "$t/claims.log" 2>&1 &
pids="$pids $!"
env DBUS_SYSTEM_BUS_ADDRESS=$sysbus FP_DRIVERS_ALLOWLIST=$driver "$var=$t/fp.socket" \
	STATE_DIRECTORY="$t/fp-state" RUNTIME_DIRECTORY="$t/fp-run" G_DEBUG=fatal-criticals \
	"$fprintd" -t > "$t/fprintd.log" 2>&1 &
pids="$pids $!"
i=0
until DBUS_SYSTEM_BUS_ADDRESS=$sysbus gdbus call --system --dest net.reactivated.Fprint \
	--object-path /net/reactivated/Fprint/Manager --method net.reactivated.Fprint.Manager.GetDefaultDevice \
	> /dev/null 2>&1; do
	i=$((i + 1)); [ $i -lt 100 ] || { cat "$t/fprintd.log"; echo "lock-fingerprint: no fprintd" >&2; exit 1; }
	sleep 0.2
done

ready='gjs -m "$1/lock-fail-closed-standins.js" "$1/logout.log" normal &
	i=0
	until gdbus call --session --dest org.gnome.SessionManager --object-path /org/gnome/SessionManager \
		--method org.gnome.SessionManager.IsInhibited 0 > /dev/null 2>&1; do
		i=$((i + 1))
		[ $i -lt 300 ] || { echo "lock-fingerprint: no stand-ins" >&2; exit 1; }
		sleep 0.2
	done
	shift 1
	exec "$@"'
env -i PATH=/usr/bin:/bin HOME="$t/home" XDG_RUNTIME_DIR="$t/run" XDG_DATA_HOME="$t/data" \
	XDG_CONFIG_HOME="$t/config" XDG_CACHE_HOME="$t/cache" XDG_STATE_HOME="$t/home/.local/state" \
	XDG_DATA_DIRS="$t/share:/usr/local/share:/usr/share" \
	GSETTINGS_BACKEND=memory GSETTINGS_SCHEMA_DIR="$t/schemas${GSETTINGS_SCHEMA_DIR:+:$GSETTINGS_SCHEMA_DIR}" \
	LANG=C.UTF-8 NO_AT_BRIDGE=1 GIO_USE_VFS=local GDK_DEBUG=no-portals VIBEOS_DENSITY=3 LOCK_CASE=fingerprint \
	LOCK_SHOTS_DIR="$t/shots" DBUS_SYSTEM_BUS_ADDRESS="$sysbus" FP_SOCKET="$t/fp.socket" CLAIMS_LOG="$t/claims.log" \
	dbus-run-session -- sh -c "$ready" sh "$t" \
	timeout -k 10 1200 "$shell" --headless --wayland --no-x11 --virtual-monitor 1080x2280 \
	--automation-script "$t/lock-fingerprint.js" > "$t/shell.log" 2>&1 || echo "shell exit $?" >> "$t/shell.log"
[ -z "$shots" ] || { mkdir -p "$shots" && cp "$t"/shots/*.png "$t/shell.log" "$t/fprintd.log" "$t/claims.log" "$shots/" 2>/dev/null || true; }
grep '^TEST\|vibeos: fingerprint\|shell exit' "$t/shell.log" || true
grep -q '^TEST ALL PASSED' "$t/shell.log" && exit 0
grep -A8 'JS ERROR\|Script failed' "$t/shell.log" || tail -30 "$t/shell.log"
exit 1
