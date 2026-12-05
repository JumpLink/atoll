#!/bin/sh
# end-cover.sh SOURCE_DIR: the cover a power off or a restart puts over the screen (endcover.js), driven by
# end-cover.js on a copy whose GNOME Shell imports are stand-ins (written here): what covers which monitor with which
# of the boot splash's pictures, the cover up and every input taken before the system is asked, and the cover gone
# again when the system says no or nothing comes of it. GLib and GdkPixbuf are real (the pictures are made by the
# test); nothing draws, no bus. Skipped (77) without GdkPixbuf's typelib.
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
gjs -c 'imports.gi.versions.GdkPixbuf = "2.0"; imports.gi.GdkPixbuf;' 2>/dev/null || { echo "no GdkPixbuf for gjs"; exit 77; }
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
cp "$here/end-cover.js" "$t/"
# the time the system is given is the test's own (300 ms): the rest is as it ships
sed -E -e "s#'gi://(Clutter|Cogl|Shell|St)'#'./gi-\1.js'#" \
    -e "s#'resource:///org/gnome/shell/ui/main.js'#'./main.js'#" \
    -e 's/^(export const GIVE_UP_MS = ).*;$/\1300;/' "$src/endcover.js" > "$t/endcover.js"
grep -q '^export const GIVE_UP_MS = 300;$' "$t/endcover.js" || { echo "end-cover.sh: GIVE_UP_MS not set" >&2; exit 1; }
cat > "$t/stand-ins.js" <<'EOF'
// What endcover.js takes from GNOME Shell: actors that keep their children and properties, the modal stack, the
// monitors, and the stage
export const state = {modal: [], monitorsChanged: null};

class Actor {
    constructor(props = {}) {
        this.children = [];
        this.parent = null;
        this.destroyed = false;
        this.x = 0;
        this.y = 0;
        Object.assign(this, props);
    }

    add_child(child) {
        child.parent = this;
        this.children.push(child);
    }

    destroy_all_children() {
        for (const child of [...this.children])
            child.destroy();
    }

    destroy() {
        this.destroy_all_children();
        if (this.parent)
            this.parent.children.splice(this.parent.children.indexOf(this), 1);
        this.parent = null;
        this.destroyed = true;
    }

    set_position(x, y) {
        this.x = x;
        this.y = y;
    }

    set_size(width, height) {
        this.width = width;
        this.height = height;
    }
}

export const Clutter = {Actor};
export const Cogl = {PixelFormat: {RGBA_8888: 'RGBA_8888', RGB_888: 'RGB_888'}};
export const Shell = {ActionMode: {NONE: 0, SYSTEM_MODAL: 4}};
export const St = {
    Widget: Actor,
    ImageContent: {
        new_with_preferred_size: (width, height) => ({
            width, height,
            set_bytes(context, bytes, format, w, h) {
                this.uploaded = [w, h, format];
            },
        }),
    },
};

export const Main = {
    pushModal(actor, params) {
        const grab = {actor, params};
        state.modal.push(grab);
        return grab;
    },
    popModal(grab) {
        state.modal.splice(state.modal.indexOf(grab), 1);
    },
    layoutManager: {
        monitors: [],
        connect(signal, handler) {
            state.monitorsChanged = handler;
            return 1;
        },
        disconnect() {
            state.monitorsChanged = null;
        },
    },
};

const stage = new Actor({width: 0, height: 0});
stage.context = {get_backend: () => ({get_cogl_context: () => ({})})};
globalThis.global = {stage};
EOF
for m in Clutter Cogl Shell St; do
	printf "import {%s as m} from './stand-ins.js';\nexport default m;\n" "$m" > "$t/gi-$m.js"
done
printf "import {Main} from './stand-ins.js';\nexport const {layoutManager, pushModal, popModal} = Main;\n" > "$t/main.js"
printf "export const Color = {black: [0, 0, 0]};\nexport const cogl = (c, a = 1) => [...c, a];\n" > "$t/palette.js"
printf "export const overWindows = actor => { actor.overWindows = true; };\n" > "$t/scanout.js"
gjs -m "$t/end-cover.js" "$t"
