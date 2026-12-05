#!/bin/sh
# shade-pages.sh SOURCE_DIR: a phone's shade turned sideways, its two pages (shadelayout.js, shadepages.js), driven by
# shade-pages.js with a stand-in of units.js for the screen's size. No shell, no device, no bus.
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
cp "$here/shade-pages.js" "$src/shadelayout.js" "$src/shadepages.js" "$t/"
cp "$here/shade-pages-units.js" "$t/units.js"
gjs -m "$t/shade-pages.js"
