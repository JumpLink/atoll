#!/bin/sh
# rotationsuggestion.sh: shell-atoll/rotationsuggestion.js, Android's rotation suggestion in GNOME's look
# (rotationsuggestion-test.js: the decisions on gjs alone, with stand-ins for the settings, the accelerometer, mutter's
# display config and the button). Not checked here: the button in a running shell and the turn on a panel (a phone
# measurement).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$(gjs -m "$here/rotationsuggestion-test.js" 2>&1) || { echo "$out"; echo "failed"; exit 1; }
echo "$out"
