#!/bin/sh
# test-live-theme.sh TEST: runs test-live-theme on a headless weston of its own (no seat, no input: the test only
# draws), with the settings in memory (the environment meson gives it). Skipped (77) without weston.
set -u
TEST=$1
command -v weston > /dev/null || { echo "test-live-theme: skipped: no weston"; exit 77; }
T=$(mktemp -d "${TMPDIR:-/tmp}/live-theme.XXXXXX")
mkdir -p "$T/run" "$T/home"
chmod 700 "$T/run"
WESTON=
trap '[ -n "$WESTON" ] && kill "$WESTON" 2> /dev/null; rm -rf "${T:?}"' EXIT
env XDG_RUNTIME_DIR="$T/run" HOME="$T/home" weston --no-config --backend=headless --renderer=pixman --shell=kiosk \
	--width=360 --height=761 --scale=1 --socket=live-theme --idle-time=0 > "$T/weston.log" 2>&1 &
WESTON=$!
i=0
while [ ! -S "$T/run/live-theme" ] && [ $i -lt 100 ]; do
	sleep 0.1
	i=$((i + 1))
done
if [ ! -S "$T/run/live-theme" ]; then
	echo "test-live-theme: weston did not start:"
	cat "$T/weston.log"
	exit 1
fi
XDG_RUNTIME_DIR="$T/run" HOME="$T/home" WAYLAND_DISPLAY=live-theme GDK_BACKEND=wayland GSK_RENDERER=cairo "$TEST"
