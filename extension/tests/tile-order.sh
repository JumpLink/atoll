#!/bin/sh
# tile-order.sh SOURCE_DIR: the quick settings tiles' order (tileorder.js) and the edit mode's grid (tilegrid.js),
# driven by tile-order.js against the real vibeos.Shell schema on a memory GSettings backend. No shell, no bus, no
# device.
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
cp "$src/tileorder.js" "$src/tilegrid.js" "$t/"
cp "$here/tile-order.js" "$t/test.js"
mkdir -p "$t/schemas"
cp "$src/../vibeos-launcher/data/vibeos.Shell.gschema.xml" "$t/schemas/"
glib-compile-schemas --strict "$t/schemas"
cd "$t"
GSETTINGS_SCHEMA_DIR="$t/schemas" GSETTINGS_BACKEND=memory GIO_USE_VFS=local \
	VIBEOS_SHELL_SCHEMA_XML="$t/schemas/vibeos.Shell.gschema.xml" gjs -m "$t/test.js"
