#!/bin/sh
# stayawake.sh: shell-atoll/stayawake.js, the Stay Awake tile's logic (stayawake-test.js: gjs alone, with stand-ins for
# gnome-session, logind, the tile, the power key and the lock screen). Not checked here: the tile and the power key in
# a running shell, gnome-session and logind themselves, and a phone that stays awake (a phone measurement).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$(gjs -m "$here/stayawake-test.js" 2>&1) || { echo "$out"; echo "failed"; exit 1; }
echo "$out"
