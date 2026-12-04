#!/bin/sh
# lock-route.sh SOURCE_DIR BUILD_DIR: every lock that comes through GNOME Shell goes to the VibeOS keyguard, and
# org.gnome.ScreenSaver stays the extension's (power.js holdShellLock; lock-route.js says what is checked). power.js
# runs on a copy whose GNOME Shell imports are stand-ins (mock/, and a main.js of this test's with the screen shield,
# the modal stack and the session modes); GLib and Gio are real, on a bus of the test's own (dbus-run-session).
# BUILD_DIR (absolute): the test makes its directory there, and nothing runs without it (the rule since 11-30, when a
# test that went on without one emptied the desk's /run).
set -eu
src=${1:?source directory}
build=${2:?build directory}
case $build in /?*) [ -d "$build" ] || { echo "lock-route: no build directory $build" >&2; exit 1; } ;;
*) echo "lock-route: the build directory must be absolute" >&2; exit 1 ;;
esac
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d "$build/lock-route.XXXXXX")
case $t in "$build"/lock-route.??????) ;; *) echo "lock-route: no directory of its own ($t)" >&2; exit 1 ;; esac
[ -d "$t" ] && [ -O "$t" ] && [ -z "$(ls -A -- "$t")" ] || { echo "lock-route: $t is not new" >&2; exit 1; }
trap 'rm -rf -- "${t:?}"' EXIT
mkdir -- "${t:?}/schemas" "${t:?}/run"
chmod 700 "${t:?}/run"
cp -- "$here/mock/shell.js" "$here/lock-route.js" "${t:?}/"
sh "$here/mock/modules.sh" "${t:?}"
# main.js: the shell's own state that power.js reaches for, as the test sets and reads it
cat > "${t:?}/main.js" <<'EOF2'
import {Main as M} from './shell.js';
export const {wm} = M;
export const layoutManager = {...M.layoutManager, connectObject() {}, disconnectObject() {}};
export let screenShield = null;
export function setScreenShield(shield) {
    screenShield = shield;
}
export const modals = [];
export function pushModal(actor, params) {
    const grab = {actor, params};
    modals.push(grab);
    return grab;
}
export function popModal(grab) {
    const i = modals.indexOf(grab);
    if (i < 0)
        throw new Error('incorrect pop');
    modals.splice(i, 1);
}
export const actionMode = 1;
export const sessionMode = {
    modes: ['vibeos'],
    get currentMode() {
        return this.modes[this.modes.length - 1];
    },
    pushMode(mode) {
        this.modes.push(mode);
    },
    popMode(mode) {
        if (this.currentMode !== mode)
            throw new Error('Invalid SessionMode.popMode');
        this.modes.pop();
    },
};
EOF2
for f in power.js keyrepeat.js; do
	sed -E -e "s#'gi://(Clutter|Meta|Shell|St)'#'./gi-\1.js'#" \
	    -e "s#'resource:///org/gnome/shell/(ui|misc)/([a-z]+\.js)'#'./\2'#" "$src/$f" > "${t:?}/$f"
done
cp "$src/../vibeos-launcher/data/vibeos.Shell.gschema.xml" "${t:?}/schemas/"
cat > "${t:?}/schemas/test-session.gschema.xml" <<'EOF2'
<schemalist>
  <schema id="org.gnome.desktop.session" path="/org/gnome/desktop/session/">
    <key name="idle-delay" type="u"><default>300</default></key>
  </schema>
  <schema id="org.gnome.desktop.peripherals.keyboard" path="/org/gnome/desktop/peripherals/keyboard/">
    <key name="repeat" type="b"><default>true</default></key>
    <key name="delay" type="u"><default>500</default></key>
    <key name="repeat-interval" type="u"><default>30</default></key>
  </schema>
</schemalist>
EOF2
glib-compile-schemas "${t:?}/schemas"
GSETTINGS_SCHEMA_DIR="${t:?}/schemas" GSETTINGS_BACKEND=memory GIO_USE_VFS=local XDG_RUNTIME_DIR="${t:?}/run" \
	dbus-run-session -- gjs -m "${t:?}/lock-route.js"
