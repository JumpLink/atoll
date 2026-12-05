// mutter's and GNOME Shell's, as rotation.js's window rule uses them (rotation-tag.sh)
import GObject from 'gi://GObject';

// connectObject as GNOME Shell's signal tracking has it: (signal, handler)... owner; disconnectObject(owner)
export class Emitter {
    constructor() {
        this.handlers = [];
    }

    connectObject(...args) {
        const owner = args.pop();
        for (let i = 0; i < args.length; i += 2)
            this.handlers.push({signal: args[i], fn: args[i + 1], owner});
    }

    disconnectObject(owner) {
        this.handlers = this.handlers.filter(h => h.owner !== owner);
    }

    emit(signal, ...args) {
        for (const h of this.handlers.filter(x => x.signal === signal))
            h.fn(this, ...args);
    }

    heard(signal, owner) {
        return this.handlers.some(h => h.signal === signal && h.owner === owner);
    }
}

// mutter's orientation manager: a GObject with its two signals, as the rule holds mutter's own handlers of them
// (GObject.signal_handlers_block_matched / unblock_matched), and the Emitter's connectObject for the rule's own
export const Sensor = GObject.registerClass({
    Signals: {'orientation-changed': {}, 'sensor-active': {}},
}, class Sensor extends GObject.Object {
    constructor(params = {}) {
        super(params);
        this.handlers = [];
    }
});
for (const method of ['connectObject', 'disconnectObject', 'heard'])
    Sensor.prototype[method] = Emitter.prototype[method];

// GNOME's touchscreen settings: the orientation lock, the user's (Android's auto-rotate, inverted); the sets recorded
export class Touchscreen extends Emitter {
    constructor(lock = false) {
        super();
        this.lock = lock;
        this.sets = [];
    }

    get_boolean(key) {
        return key === 'orientation-lock' ? this.lock : false;
    }

    set_boolean(key, value) {
        this.sets.push([key, value]);
        if (key === 'orientation-lock' && value !== this.lock) {
            this.lock = value;
            this.emit('changed::orientation-lock');
        }
    }
}

// a window, with a toplevel tag that a client sets (xdg_toplevel_tag_manager_v1.set_toplevel_tag)
export class Win extends Emitter {
    constructor(name, app) {
        super();
        Object.assign(this, {name, app, tag: null, minimized: false});
    }

    get_tag() {
        return this.tag;
    }

    // as meta_window_set_tag: notify::tag only when it changes
    setTag(tag) {
        if (tag === this.tag)
            return;
        this.tag = tag;
        this.emit('notify::tag');
    }

    get_window_type() {
        return 0;
    }
}

const ORIENTATION = {UNDEFINED: 0, NORMAL: 1, BOTTOM_UP: 2, LEFT_UP: 3, RIGHT_UP: 4};

// Meta: 'tags', a mutter with xdg-toplevel-tag (its MetaWindow has get_tag); 'old', one without
export function meta(version) {
    class Window {}
    if (version === 'tags')
        Window.prototype.get_tag = Win.prototype.get_tag;
    return {Window, Orientation: ORIENTATION, WindowType: {NORMAL: 0}};
}

// an app, with its desktop file's X-Phone-Orientation (or none)
export function app(orientation = null) {
    const info = {get_string: key => key === 'X-Phone-Orientation' ? orientation : null};
    return {get_app_info: () => info};
}

export const Shell = {
    WindowTracker: {get_default: () => ({get_window_app: win => win?.app ?? null})},
    AppSystem: {_system: new Emitter(), get_default() {
        return this._system;
    }},
    AppState: {STOPPED: 0, STARTING: 1, RUNNING: 2},
};

export const Main = {layoutManager: new Emitter()};
