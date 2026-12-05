#!/bin/sh
# rotation-suggest.sh SOURCE_DIR: Android's rotation suggestion (rotation.js: with the user's orientation lock on, the
# phone turned the other way shows a button in the corner that is bottom-right as it is held; rotatebutton.js draws
# it), driven by rotation-suggest.js on copies of rotation.js whose GNOME Shell imports are rotation-tag.sh's
# stand-ins, for a phone and for a tablet, the button a stand-in that records what it is told and SUGGEST_MS 600 ms
# instead of 3 s (2.4 s emulated). GLib and Gio are real. The accelerometer is a stand-in iio-sensor-proxy and the panel a stand-in
# org.gnome.Mutter.DisplayConfig, both on a bus of the test's own (dbus-run-session, as the system bus too).
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
cp "$here/rotation-suggest.js" "$here/rotation-tag-stand-ins.js" "$src/turns.js" "$t/"
# the button's time on screen: long enough to see it shown first, four times that emulated (qemu)
ms=600
[ -z "${VIBEOS_TEST_EMULATED:-}" ] || ms=2400
for v in phone tablet; do
	units=./units.js
	[ $v = phone ] || units=./units-tablet.js
	sed -E -e "s#'gi://Meta'#'./gi-Meta.js'#" -e "s#'gi://Shell'#'./gi-Shell.js'#" \
	    -e "s#'gi://GIRepository\?version=3.0'#'./gi-GIRepository.js'#" \
	    -e "s#'resource:///org/gnome/shell/ui/main.js'#'./main.js'#" -e "s#'\./units\.js'#'$units'#" \
	    -e "s#^const SUGGEST_MS = 3000;\$#const SUGGEST_MS = $ms;#" "$src/rotation.js" > "$t/rotation-$v.js"
	grep -q "^const SUGGEST_MS = $ms;\$" "$t/rotation-$v.js" || { echo "rotation.js: no SUGGEST_MS to shorten" >&2; exit 1; }
	grep -q "from '$units';\$" "$t/rotation-$v.js" || { echo "rotation.js: no units.js import" >&2; exit 1; }
done
# a mutter without toplevel tags (no get_tag): the tags' rule is rotation-tag.sh's
printf "import {meta} from './rotation-tag-stand-ins.js';\nexport default meta('old');\n" > "$t/gi-Meta.js"
printf "import {Shell as m} from './rotation-tag-stand-ins.js';\nexport default m;\n" > "$t/gi-Shell.js"
printf "import {Main} from './rotation-tag-stand-ins.js';\nexport const {layoutManager} = Main;\n" > "$t/main.js"
printf "export const TABLET = false;\n" > "$t/units.js"
printf "export const TABLET = true;\n" > "$t/units-tablet.js"
printf "export const coveredTurn = apply => apply();\nexport function dropCover() {}\n" > "$t/turn.js"
# every window is the phone's (screens.js: one screen; its rule is its own)
printf "export const onPhone = () => true;\n" > "$t/screens.js"
printf "export default {Repository: {dup_default: () => null}};\n" > "$t/gi-GIRepository.js"
# the button: what it is told, in order
cat > "$t/rotatebutton.js" <<'EOF'
export const buttons = [];
export class RotateButton {
    constructor(onTap) {
        Object.assign(this, {onTap, shown: false, corner: null, angle: null, calls: [], destroyed: false});
        buttons.push(this);
    }

    show(corner, angle) {
        Object.assign(this, {shown: true, corner, angle});
        this.calls.push(`show ${corner} ${angle}`);
    }

    hide(fade) {
        if (!this.shown)
            return;
        this.shown = false;
        this.calls.push(fade ? 'fade' : 'gone');
    }

    destroy() {
        this.destroyed = true;
    }
}
EOF
mkdir -m 700 "$t/run" "$t/home"
GIO_USE_VFS=local XDG_RUNTIME_DIR="$t/run" HOME="$t/home" XDG_CONFIG_HOME="$t/home/.config" \
	XDG_STATE_HOME="$t/home/.local/state" XDG_CACHE_HOME="$t/home/.cache" XDG_DATA_HOME="$t/home/.local/share" \
	dbus-run-session -- sh -c 'DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS exec gjs -m "$1"' sh \
	"$t/rotation-suggest.js"
