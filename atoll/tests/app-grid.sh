#!/bin/sh
# app-grid.sh [SHELL [VIBEOS_EXTENSION]]: the app grid of GNOME Shell Mobile's phone layout in the atoll mode holds
# GNOME's favourite apps (app-grid.js checks it). The phone layout has no dash, and the grid leaves out every favourite
# for the dash to show; VibeOS's gnome-shell 51.1.mobile.22 kept the favourites it had loaded before the size class
# became the phone's, so Web, Files, Software and Calculator, the apps Atoll switches to, were in neither (atoll/sim,
# 2026-12-10). shell-atoll forgets them on the phone. SHELL must be GNOME Shell Mobile (gestures.sh says why).
#
# The apps are stand-ins: a desktop file each, under GNOME's default favourites' IDs. The shell runs as on the 6T, a
# handset at the panel's logical size. WITHOUT_ATOLL=1 runs the same with no extension at all.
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
echo "$("$shell" --version), the phone's app grid in the atoll mode:"
. "$here/headless-shell.sh"
export CHASSIS=handset SHELL_MONITOR=${SHELL_MONITOR:-360x780}
shell_setup
mkdir -p "$t/share/applications"
for id in org.gnome.Epiphany org.gnome.Nautilus org.gnome.Software org.gnome.Calculator org.gnome.Calendar \
	org.gnome.TextEditor; do
	printf '[Desktop Entry]\nType=Application\nName=%s\nExec=true\n' "${id#org.gnome.}" > "$t/share/applications/$id.desktop"
done
if [ "${WITHOUT_ATOLL:-}" = 1 ]; then
	echo "  (without shell@atoll)"
	printf '{"parentMode": "user", "enabledExtensions": [], "lockedStartup": true}\n' > "$t/share/gnome-shell/modes/atoll.json"
fi
shell_run "$here/app-grid.js"
shell_report
[ $FAILS -eq 0 ] && echo "all ok" || echo "$FAILS failed"
exit $FAILS
