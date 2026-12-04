#!/bin/sh
# scale-class.sh SOURCE_DIR: units.js's device class against Display size steps at runtime (scale-class-check.js).
# units.js and shadelayout.js run with GNOME Shell's two modules units.js imports as stand-ins, a made-up primary
# monitor whose size and scale the test changes, and a monitors-changed it fires itself. No shell, device or bus.
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d) || exit 1
trap 'rm -rf "${t:?}"' EXIT
cp "$src/shadelayout.js" "$here/scale-class-check.js" "$t/"
sed -E -e "s#'resource:///org/gnome/shell/ui/main.js'#'./main.js'#" \
    -e "s#'resource:///org/gnome/shell/misc/signals.js'#'./signals.js'#" "$src/units.js" > "$t/units.js"
# the layout manager's monitors-changed, fired by the test (monitorsChanged())
cat > "$t/main.js" <<'EOF'
const handlers = new Map();
let next = 1;
export const layoutManager = {
    connect(signal, fn) {
        handlers.set(next, [signal, fn]);
        return next++;
    },
    disconnect(id) {
        handlers.delete(id);
    },
};
export function monitorsChanged() {
    for (const [signal, fn] of [...handlers.values()]) {
        if (signal === 'monitors-changed')
            fn();
    }
}
export const handlerCount = () => handlers.size;
EOF
cat > "$t/signals.js" <<'EOF'
export class EventEmitter {
    constructor() {
        this._handlers = new Map();
        this._next = 1;
    }

    connect(signal, fn) {
        this._handlers.set(this._next, [signal, fn]);
        return this._next++;
    }

    disconnect(id) {
        this._handlers.delete(id);
    }

    emit(signal, ...args) {
        for (const [name, fn] of [...this._handlers.values()]) {
            if (name === signal)
                fn(this, ...args);
        }
    }
}
EOF
cd "$t"
env -u VIBEOS_DENSITY HOME="$t" GIO_USE_VFS=local gjs -m "$t/scale-class-check.js"
