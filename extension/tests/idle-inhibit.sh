#!/bin/sh
# idle-inhibit.sh SOURCE_DIR: idleinhibit.js (the apps' idle inhibitors as the screen's timeout counts them, and the
# shell's org.freedesktop.ScreenSaver), driven by idle-inhibit.js on a copy whose GNOME Shell imports are stand-ins
# (the app system, the window tracker, the focus, Signals), against a stand-in gnome-session and MPRIS player on a bus
# of the test's own (dbus-run-session). GLib and Gio are real.
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
cp "$here/idle-inhibit.js" "$t/"
sed -E -e "s#'gi://Shell'#'./gi-Shell.js'#" \
	-e "s#'resource:///org/gnome/shell/misc/signals.js'#'./signals.js'#" "$src/idleinhibit.js" > "$t/idleinhibit.js"
grep -q "from './gi-Shell.js';\$" "$t/idleinhibit.js" || { echo "idleinhibit.js: no Shell import" >&2; exit 1; }
grep -q "from './signals.js';\$" "$t/idleinhibit.js" || { echo "idleinhibit.js: no Signals import" >&2; exit 1; }
cat > "$t/stand-ins.js" <<'EOF'
// the shell's apps (ids without .desktop), windows ({app}), PIDs' apps, and the display's focus
export const apps = new Set();
export const windows = [];
export const pidApps = new Map();
const app = id => ({get_id: () => `${id}.desktop`});
export const appSystem = {
    lookup_app: id => apps.has(id.replace(/\.desktop$/, '')) ? app(id.replace(/\.desktop$/, '')) : null,
    lookup_startup_wmclass: () => null,
    lookup_desktop_wmclass: () => null,
};
// (its signals: connect, disconnect, and emit and handlers for the test)
const trackerHandlers = new Map();
let trackerNext = 0;
export const tracker = {
    get_window_app: win => win?.app ? app(win.app) : null,
    get_app_from_pid: pid => pidApps.has(pid) ? app(pidApps.get(pid)) : null,
    connect(signal, callback) {
        trackerHandlers.set(++trackerNext, {signal, callback});
        return trackerNext;
    },
    disconnect: id => trackerHandlers.delete(id),
    emit: signal => [...trackerHandlers.values()].filter(h => h.signal === signal).forEach(h => h.callback()),
    handlers: signal => [...trackerHandlers.values()].filter(h => h.signal === signal).length,
};
export class EventEmitter {
    constructor() {
        this._handlers = [];
    }

    connectObject(...args) {
        const owner = args.pop();
        for (let i = 0; i < args.length; i += 2)
            this._handlers.push({signal: args[i], callback: args[i + 1], owner});
    }

    disconnectObject(owner) {
        this._handlers = this._handlers.filter(h => h.owner !== owner);
    }

    emit(signal, ...args) {
        for (const h of [...this._handlers])
            if (h.signal === signal)
                h.callback(this, ...args);
    }
}
export const display = new EventEmitter();
display.focus_window = null;
display.focus = win => {
    display.focus_window = win;
    display.emit('notify::focus-window');
};
globalThis.global = {display};
EOF
printf "import {appSystem, tracker} from './stand-ins.js';\nexport default {AppSystem: {get_default: () => appSystem}, WindowTracker: {get_default: () => tracker}};\n" > "$t/gi-Shell.js"
printf "export {EventEmitter} from './stand-ins.js';\n" > "$t/signals.js"
mkdir -m 700 "$t/run" "$t/home"
GIO_USE_VFS=local XDG_RUNTIME_DIR="$t/run" HOME="$t/home" XDG_CONFIG_HOME="$t/home/.config" \
	XDG_CACHE_HOME="$t/home/.cache" XDG_DATA_HOME="$t/home/.local/share" \
	dbus-run-session -- gjs -m "$t/idle-inhibit.js"
