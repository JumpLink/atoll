#!/bin/sh
# rotation-tag.sh SOURCE_DIR: a window's own orientation (rotation.js: its toplevel tag, "vibeos-orientation:landscape"
# or ":portrait", read before its app's X-Phone-Orientation and followed as it changes; a mutter without tags reads
# the desktop file alone), driven by rotation-tag.js on two copies of rotation.js whose GNOME Shell imports are its own
# stand-ins: one with a MetaWindow that has get_tag, one without. GLib and Gio are real; the panel is not turned (the
# holds are recorded) and no window is real. The turn of the phone is read from a stand-in iio-sensor-proxy on a bus
# of the test's own (dbus-run-session, as the system bus).
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
cp "$here/rotation-tag.js" "$here/rotation-tag-stand-ins.js" "$src/service.js" "$t/"
for v in tags old; do
	sed -E -e "s#'gi://Meta'#'./gi-Meta-$v.js'#" -e "s#'gi://Shell'#'./gi-Shell.js'#" \
	    -e "s#'gi://GIRepository\?version=3.0'#'./gi-GIRepository.js'#" \
	    -e "s#'resource:///org/gnome/shell/ui/main.js'#'./main.js'#" "$src/rotation.js" > "$t/rotation-$v.js"
	printf "import {meta} from './rotation-tag-stand-ins.js';\nexport default meta('%s');\n" "$v" > "$t/gi-Meta-$v.js"
done
printf "import {Shell as m} from './rotation-tag-stand-ins.js';\nexport default m;\n" > "$t/gi-Shell.js"
printf "import {Main} from './rotation-tag-stand-ins.js';\nexport const {layoutManager} = Main;\n" > "$t/main.js"
printf "export const TABLET = false;\n" > "$t/units.js"
# the tracking inhibit is looked up as the rule is made, which the test does not do (a desk may lack the typelib)
printf "export default {Repository: {dup_default: () => null}};\n" > "$t/gi-GIRepository.js"
# the system bus is the test's own (iio-sensor-proxy there is the test's), and so is the runtime directory
mkdir -m 700 "$t/run"
GIO_USE_VFS=local XDG_RUNTIME_DIR="$t/run" \
	dbus-run-session -- sh -c 'DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS exec gjs -m "$1"' sh "$t/rotation-tag.js"
