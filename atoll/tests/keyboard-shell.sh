#!/bin/sh
# keyboard-shell.sh [SHELL [VIBEOS_EXTENSION]]: shell@atoll announces the keyboard on vibeos.Shell as VibeOS's own extension
# does (JumpLink/atoll#1), for Priel's PrielKeyboardInset. keyboard-shell.js says what is checked. The slides need
# keyboard/motion.js of VibeOS's extension (pulpoff/vibeos#58); a VIBEOS_EXTENSION without it checks KeyboardOverlap alone.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
pkg=$here/..
shell=${1:-gnome-shell}
vibeos=$(cd "${2:-$pkg/../extension}" && pwd)
FAILS=0
echo "$("$shell" --version), shell@atoll's vibeos.Shell (keyboard):"
. "$here/headless-shell.sh"
shell_setup
# the app whose desktop file says the keys are over its window
mkdir -p "$t/share/applications"
cat > "$t/share/applications/test.atoll.KeyboardOverlay.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=KeyboardOverlay
Exec=true
X-Vibeos-Keyboard=overlay
DESKTOP
cp "$vibeos/tests/keyboard-overlay-client.js" "$t/"
shell_run "$here/keyboard-shell.js"
shell_report
[ $FAILS -eq 0 ] && echo "all ok" || echo "$FAILS failed"
exit $FAILS
