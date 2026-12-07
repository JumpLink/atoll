#!/bin/sh
# fingerprint-unlock.sh SOURCE_DIR: fingerprint.js (fingerprint unlock on the lock screen) on a stand-in keyguard and
# power, against a stand-in fprintd (net.reactivated.Fprint, its Manager and one Device) on the test's own bus in
# place of the system bus (fingerprint-unlock-check.js). No shell, sensor, fprintd or polkit is reached; HOME, the
# runtime directory and the bus are the test's own.
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
cp "$src/fingerprint.js" "$src/l10n.js" "$here/fingerprint-unlock-check.js" "$t/"
mkdir -p "$t/run" "$t/home" "$t/tmp"
chmod 700 "$t/run"
cd "$t"
HOME="$t/home" TMPDIR="$t/tmp" XDG_RUNTIME_DIR="$t/run" XDG_CONFIG_HOME="$t/home/.config" GIO_USE_VFS=local \
	dbus-run-session -- gjs -m "$t/fingerprint-unlock-check.js"
