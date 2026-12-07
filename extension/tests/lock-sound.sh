#!/bin/sh
# lock-sound.sh SOURCE_DIR: locksound.js (a tablet's lock and unlock sounds: when, which file, how loud, when silent,
# which are held ready) and units.js's deviceIsTablet() against made-up data dirs and monitors, a stand-in keyguard,
# power and ready sounds, a memory GSettings backend with the real vibeos.Shell schema and stand-ins for feedbackd's and
# org.gnome.desktop.notifications' schemas (lock-sound-check.js). No sound is played and no shell, device or sound
# server is reached; HOME, the runtime directory and the session bus are the test's own.
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
cp "$src/locksound.js" "$src/readysound.js" "$src/notifysound.js" "$src/sounds.js" "$src/flagfile.js" "$t/"
# appwindows.js (notifysound.js's sameApp) with its GNOME Shell imports as stand-ins: sameApp uses neither
sed -E -e "s#'gi://(Meta|Shell)'#'./gi-\1.js'#" "$src/appwindows.js" > "$t/appwindows.js"
printf "export default {};\n" > "$t/gi-Meta.js"
printf "export default {};\n" > "$t/gi-Shell.js"
cp "$here/lock-sound-check.js" "$t/"
# units.js with GNOME Shell's two modules it imports as stand-ins: deviceIsTablet() is given its monitors
sed -E -e "s#'resource:///org/gnome/shell/ui/main.js'#'./main.js'#" \
    -e "s#'resource:///org/gnome/shell/misc/signals.js'#'./signals.js'#" "$src/units.js" > "$t/units.js"
printf "export const layoutManager = null;\n" > "$t/main.js"
printf "export class EventEmitter {\n    emit() {}\n}\n" > "$t/signals.js"
mkdir -p "$t/schemas" "$t/run" "$t/home" "$t/tmp"
cp "$src/../vibeos-launcher/data/vibeos.Shell.gschema.xml" "$t/schemas/"
cat > "$t/schemas/org.sigxcpu.feedbackd.gschema.xml" <<'XML'
<schemalist><schema id="org.sigxcpu.feedbackd" path="/org/sigxcpu/feedbackd/">
  <key name="profile" type="s"><default>'full'</default></key>
</schema></schemalist>
XML
cat > "$t/schemas/org.gnome.desktop.notifications.gschema.xml" <<'XML'
<schemalist><schema id="org.gnome.desktop.notifications" path="/org/gnome/desktop/notifications/">
  <key name="show-banners" type="b"><default>true</default></key>
</schema></schemalist>
XML
glib-compile-schemas "$t/schemas"
chmod 700 "$t/run"
cd "$t"
HOME="$t/home" TMPDIR="$t/tmp" XDG_RUNTIME_DIR="$t/run" XDG_CONFIG_HOME="$t/home/.config" \
	GSETTINGS_SCHEMA_DIR="$t/schemas" GSETTINGS_BACKEND=memory GIO_USE_VFS=local \
	dbus-run-session -- gjs -m "$t/lock-sound-check.js"
