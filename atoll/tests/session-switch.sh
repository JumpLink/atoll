#!/bin/sh
# session-switch.sh [SHELL [VIBEOS_EXTENSION]]: shell@atoll's "Switch Session…" in GNOME Shell Mobile's power menu
# (shell-atoll/sessionswitch.js). session-switch.js, inside the shell, makes the part with a sessions directory of its
# own and a stand-in for pkexec: it checks the item, the dialog's list, and the command Switch runs. Nothing is
# switched, here or on a phone.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
pkg=$here/..
shell=${1:-gnome-shell}
vibeos=$(cd "${2:-$pkg/../extension}" && pwd)
FAILS=0
echo "$("$shell" --version 2>/dev/null || echo "no $shell"), Switch Session:"
. "$here/headless-shell.sh"
shell_setup
shell_run "$here/session-switch.js"
shell_report
[ $FAILS -eq 0 ] && echo "all ok" || echo "$FAILS failed"
exit $FAILS
