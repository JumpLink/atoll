#!/bin/sh
# gestures.sh [SHELL [VIBEOS_EXTENSION]]: GNOME Mobile's own touch gestures in the atoll mode, with shell@atoll
# running (gestures.js says which). SHELL must be GNOME Shell Mobile (/opt/gnome-mobile/bin/gnome-shell, from VibeOS's
# vibeos-mobile-shell, with GSETTINGS_SCHEMA_DIR=/opt/gnome-mobile/share/glib-2.0/schemas); Debian's gnome-shell has
# none of these gestures, and the test is skipped (77) with it.
#
# On the 6T's first Atoll session (2026-12-05) a swipe neither closed nor minimised the app, and the shell logged
# "Invalid position -0.…" from swipeTracker.js dozens of times: the lines are counted here too. The cause: a held
# startup left the overview's controls unallocated until a gesture showed the overview (VibeOS's
# patches/gnome-shell/0010; shell-atoll lays them out until /opt/gnome-mobile carries it).
#
# The shell runs as on the 6T: a handset (a hostnamed stand-in) and the panel's logical size, 1080x2340 at scale 3, so
# GNOME Shell Mobile takes its phone layout. WITHOUT_ATOLL=1 runs the same with no extension at all: whether a failure
# is GNOME Shell Mobile's own or Atoll's.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
pkg=$here/..
shell=${1:-gnome-shell}
vibeos=$(cd "${2:-$pkg/../extension}" && pwd)
FAILS=0
case $(readlink -f "$(command -v "$shell")") in
*/gnome-mobile/*) ;;
*) echo "$shell is not GNOME Shell Mobile: skipped"; exit 77 ;;
esac
echo "$("$shell" --version), GNOME Mobile's gestures in the atoll mode:"
. "$here/headless-shell.sh"
export CHASSIS=handset SHELL_MONITOR=${SHELL_MONITOR:-360x780}
shell_setup
cp "$here/gestures-client.js" "$t/"
if [ "${WITHOUT_ATOLL:-}" = 1 ]; then
	echo "  (without shell@atoll)"
	printf '{"parentMode": "user", "enabledExtensions": [], "lockedStartup": true}\n' > "$t/share/gnome-shell/modes/atoll.json"
fi
shell_run "$here/gestures.js"
shell_report
echo "  LOG 'Invalid position' lines: $(grep -c 'Invalid position' "$t/shell.log" || true)"
[ $FAILS -eq 0 ] && echo "all ok" || echo "$FAILS failed"
exit $FAILS
