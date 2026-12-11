#!/bin/sh
# quicksettings-pull.sh [SHELL [VIBEOS_EXTENSION]]: the quick settings open with a finger pulled down from the top bar
# (GNOME Shell Mobile's quicksettings-pull-down), in the atoll mode with shell@atoll running (quicksettings-pull.js says
# which cases). SHELL must be GNOME Shell Mobile; one without the panel's pan gesture is skipped (77).
#
# On 2026-12-10 neither build opened them by touch in the simulator: the top bar's window-drag click gesture recognizes
# on press and cancelled the pan gesture of the pull-down on every touch (gnome-shell-mobile atoll-51, panel.js).
#
# The shell runs as on the 6T: a handset (a hostnamed stand-in) at the panel's logical size, 360x780.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
pkg=$here/..
shell=${1:-gnome-shell}
vibeos=$(cd "${2:-$pkg/../extension}" && pwd)
FAILS=0
echo "$("$shell" --version), the quick settings pulled down in the atoll mode:"
. "$here/headless-shell.sh"
export CHASSIS=handset SHELL_MONITOR=${SHELL_MONITOR:-360x780}
shell_setup
cp "$here/gestures-client.js" "$t/"
shell_run "$here/quicksettings-pull.js"
grep -q ': TEST SKIP' "$t/shell.log" && { echo "  skipped: not GNOME Shell Mobile"; exit 77; }
shell_report
[ $FAILS -eq 0 ] && echo "all ok" || echo "$FAILS failed"
exit $FAILS
