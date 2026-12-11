#!/bin/sh
# first-pin.sh [SHELL [VIBEOS_EXTENSION]]: the PIN a freshly installed phone asks for before its lock screen takes any
# secret (shell-atoll/firstpin.js). first-pin.js, inside the shell, makes the part with a form directory of its own, a
# stand-in for pkexec that records what the helper would be given, and a stand-in for the unlock: it checks when the
# dialog is asked for at all, the two questions, and the one call that sets the PIN. No password is changed, here or on
# a phone. The helper's own end of it is tests/password.sh.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
pkg=$here/..
shell=${1:-gnome-shell}
vibeos=$(cd "${2:-$pkg/../extension}" && pwd)
FAILS=0
echo "$("$shell" --version 2>/dev/null || echo "no $shell"), the first PIN:"
. "$here/headless-shell.sh"
shell_setup
shell_run "$here/first-pin.js"
shell_report
[ $FAILS -eq 0 ] && echo "all ok" || echo "$FAILS failed"
exit $FAILS
