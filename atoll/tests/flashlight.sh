#!/bin/sh
# flashlight.sh: shell-atoll/flashlight.js, the flashlight tile's logic (flashlight-test.js: gjs alone, on a fake
# /sys/class/leds, with stand-ins for logind's SetBrightness, the quick settings and the tile). Not checked here: the
# tile in a running shell, logind granting the write, and a real LED (a phone measurement).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$(gjs -m "$here/flashlight-test.js" 2>&1) || { echo "$out"; echo "failed"; exit 1; }
echo "$out"
