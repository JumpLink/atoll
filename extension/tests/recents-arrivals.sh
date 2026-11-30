#!/bin/sh
# recents-arrivals.sh SOURCE_DIR: a window that maps by itself while recents is up (recents.js: a new card in front,
# minimized, recents stays; a call coming in still takes the screen), and an Android app's close never SIGKILLed,
# driven by recents-arrivals.js on a copy of recents.js whose imports are stand-ins: GLib is real, Gio is real but for
# the processes it would start; GNOME Shell's, mutter's and the extension's other modules are stand-ins the test
# writes beside it. Nothing is drawn, no window is real and no bus is used.
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
cp "$here/recents-arrivals.js" "$t/"
sed -E -e "s#'gi://(Clutter|GdkPixbuf|Gio|Meta|Shell|St)'#'./gi-\1.js'#" \
    -e "s#'resource:///org/gnome/shell/ui/main.js'#'./main.js'#" "$src/recents.js" > "$t/recents.js"
gjs -m "$t/recents-arrivals.js" "$t"
