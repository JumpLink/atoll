#!/bin/sh
# wordsuggestions.sh: shell-atoll/wordsuggestions.js, which fills GNOME's keyboard strip from VibeOS's
# keyboard/suggest.js and its word lists (wordsuggestions-test.js: the glue on gjs alone, with stand-ins for the shell's
# input method and strip). Not checked here: the strip in a running shell (a phone measurement).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$(gjs -m "$here/wordsuggestions-test.js" 2>&1) || { echo "$out"; echo "failed"; exit 1; }
echo "$out"
