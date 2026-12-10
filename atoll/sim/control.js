// The simulator's remote control: GNOME Shell's automation script (--automation-script), started with the shell and
// never ending, that serves org.atoll.Sim on the shell's own session bus. atoll-sim (the CLI and its MCP server)
// calls it through `podman exec … gdbus`; nothing outside the container can reach that bus.
//
// Coordinates are the stage's (logical pixels, origin top left); a screenshot has the monitor's scale on top.
// Touch, keys and the pointer come from virtual input devices of this shell's own, as gestures.js makes them.
// Eval runs JavaScript in the shell, as Looking Glass does: the simulator is a test bench, never a phone.
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

import {IFACE} from './iface.js';

Gio._promisify(Shell.Screenshot.prototype, 'screenshot_stage_to_content');
Gio._promisify(Shell.Screenshot, 'composite_to_stream');



const sleep = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));
async function until(cond, ms) {
    const end = Date.now() + ms;
    while (Date.now() < end) {
        if (cond())
            return true;
        await sleep(50);
    }
    return cond();
}
const now = () => GLib.get_monotonic_time();
const AsyncFunction = Object.getPrototypeOf(async () => {}).constructor;

const devices = {};
function device(type) {
    devices[type] ??= global.stage.context.get_backend().get_default_seat().create_virtual_device(type);
    return devices[type];
}
const touch = () => device(Clutter.InputDeviceType.TOUCHSCREEN_DEVICE);
const keyboard = () => device(Clutter.InputDeviceType.KEYBOARD_DEVICE);
const pointer = () => device(Clutter.InputDeviceType.POINTER_DEVICE);

// one finger along PATH over MS, a motion every frame
async function stroke(path, ms, holdMs = 0) {
    touch().notify_touch_down(now(), 0, ...path[0]);
    if (holdMs)
        await sleep(holdMs);
    const legMs = ms / Math.max(1, path.length - 1);
    for (let leg = 1; leg < path.length; leg++) {
        const [x0, y0] = path[leg - 1];
        const [x1, y1] = path[leg];
        const steps = Math.max(2, Math.round(legMs / 16));
        for (let i = 1; i <= steps; i++) {
            await sleep(16);
            touch().notify_touch_motion(now(), 0, x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
        }
    }
    await sleep(16);
    touch().notify_touch_up(now(), 0);
}

const MODIFIERS = {
    ctrl: Clutter.KEY_Control_L, control: Clutter.KEY_Control_L, shift: Clutter.KEY_Shift_L,
    alt: Clutter.KEY_Alt_L, super: Clutter.KEY_Super_L, meta: Clutter.KEY_Super_L,
};
function keysym(name) {
    if ([...name].length === 1)
        return Clutter.unicode_to_keysym(name.codePointAt(0));
    const sym = Clutter[`KEY_${name}`];
    if (sym === undefined)
        throw new Error(`no key named ${name} (Clutter.KEY_${name})`);
    return sym;
}
async function press(syms) {
    for (const s of syms)
        keyboard().notify_keyval(now(), s, Clutter.KeyState.PRESSED);
    await sleep(20);
    for (const s of [...syms].reverse())
        keyboard().notify_keyval(now(), s, Clutter.KeyState.RELEASED);
    await sleep(20);
}

function box(actor) {
    const [x, y] = actor.get_transformed_position();
    const [w, h] = actor.get_transformed_size();
    return {x: Math.round(x), y: Math.round(y), w: Math.round(w), h: Math.round(h),
        center: [Math.round(x + w / 2), Math.round(y + h / 2)]};
}

function windowInfo(w) {
    const app = Shell.WindowTracker.get_default().get_window_app(w);
    const r = w.get_frame_rect();
    return {title: w.get_title(), app: app?.get_id() ?? null, wmClass: w.get_wm_class(),
        x: r.x, y: r.y, w: r.width, h: r.height, minimized: w.minimized,
        focused: global.display.focus_window === w};
}

let ready = false;
function state() {
    const m = Main.layoutManager.primaryMonitor;
    const atoll = Main.extensionManager?.lookup('shell@atoll');
    return {
        ready,
        mode: Main.sessionMode.currentMode,
        locked: Main.screenShield?.locked ?? null,
        overview: Main.overview.visible,
        sizeClass: Main.layoutManager.size_class ?? null,
        monitor: m ? {x: m.x, y: m.y, w: m.width, h: m.height, scale: m.geometry_scale} : null,
        keyboard: Main.keyboard?.visible ?? null,
        extensions: Main.sessionMode.enabledExtensions,
        atoll: atoll ? {state: atoll.state, running: atoll.stateObj?._started === true, error: atoll.error || null} : null,
        windows: global.display.list_all_windows().filter(w => !w.skip_taskbar).map(windowInfo),
    };
}

function texts(actor) {
    const out = [];
    if (actor instanceof St.Label)
        out.push(actor.text);
    if (actor.accessible_name)
        out.push(actor.accessible_name);
    if (actor.app?.get_name)
        out.push(actor.app.get_name());
    return out.filter(Boolean);
}
// the shell's own visible actors whose text (a label, an accessible name, an app icon's app) holds NEEDLE; "target"
// is the nearest reactive ancestor, the thing a tap takes. The apps' widgets are not the shell's: a screenshot shows them
function find(needle) {
    const n = needle.toLowerCase();
    const hits = [];
    const walk = actor => {
        if (!actor.visible || hits.length >= 50)
            return;
        const match = texts(actor).find(t => t.toLowerCase().includes(n));
        if (match && actor.mapped) {
            let target = actor;
            while (target && !target.reactive)
                target = target.get_parent();
            hits.push({text: match, type: actor.constructor.name, ...box(actor),
                target: target && target !== global.stage ? {type: target.constructor.name, ...box(target)} : null});
        }
        actor.get_children().forEach(walk);
    };
    walk(global.stage);
    return hits;
}

function lookupApp(id) {
    const apps = Shell.AppSystem.get_default();
    const app = apps.lookup_app(id) ?? apps.lookup_app(`${id}.desktop`) ??
        apps.get_installed().map(i => apps.lookup_app(i.get_id())).filter(Boolean)
            .find(a => a.get_name().toLowerCase() === id.toLowerCase());
    if (!app)
        throw new Error(`no app ${id}`);
    return app;
}

const methods = {
    State: async () => JSON.stringify(state()),
    async Screenshot(path) {
        const file = Gio.File.new_for_path(path);
        const stream = file.replace(null, false, Gio.FileCreateFlags.REPLACE_DESTINATION, null);
        try {
            // the stage's content, as GNOME's screenshot UI takes it: Shell.Screenshot.screenshot() fails headless
            const [content, scale] = await new Shell.Screenshot().screenshot_stage_to_content();
            await Shell.Screenshot.composite_to_stream(content.get_texture(), 0, 0, -1, -1, scale,
                null, 0, 0, 1, stream);
        } finally {
            stream.close(null);
        }
        const m = Main.layoutManager.primaryMonitor;
        return JSON.stringify({path, w: m.width, h: m.height, scale: m.geometry_scale});
    },
    Tap: (x, y) => stroke([[x, y], [x, y]], 50),
    LongPress: (x, y, ms) => stroke([[x, y], [x, y]], 50, ms || 800),
    Swipe: (x0, y0, x1, y1, ms) => stroke([[x0, y0], [x1, y1]], ms || 300),
    async Click(x, y, button) {
        pointer().notify_absolute_motion(now(), x, y);
        await sleep(30);
        pointer().notify_button(now(), button || Clutter.BUTTON_PRIMARY, Clutter.ButtonState.PRESSED);
        await sleep(30);
        pointer().notify_button(now(), button || Clutter.BUTTON_PRIMARY, Clutter.ButtonState.RELEASED);
    },
    async Scroll(x, y, dx, dy) {
        pointer().notify_absolute_motion(now(), x, y);
        await sleep(30);
        pointer().notify_scroll_continuous(now(), dx, dy, Clutter.ScrollSource.FINGER, Clutter.ScrollFinishFlags.NONE);
        await sleep(30);
        pointer().notify_scroll_continuous(now(), 0, 0, Clutter.ScrollSource.FINGER,
            Clutter.ScrollFinishFlags.HORIZONTAL | Clutter.ScrollFinishFlags.VERTICAL);
    },
    async Type(text) {
        for (const ch of text)
            await press([ch === '\n' ? Clutter.KEY_Return : keysym(ch)]);
    },
    async Key(combo) {
        const parts = combo.split('+');
        const key = parts.pop();
        await press([...parts.map(p => MODIFIERS[p.toLowerCase()] ?? keysym(p)), keysym(key)]);
    },
    async Launch(id) {
        const app = lookupApp(id);
        const before = app.get_n_windows();
        app.activate();
        await until(() => app.get_n_windows() > before || app.get_state() === Shell.AppState.RUNNING, 60000);
        // as a tap on the app's icon does: the app shown, the overview gone
        Main.overview.hide();
        await until(() => !Main.overview.visible && !Main.overview.animationInProgress, 5000);
        // and focused, so that the keys typed next go to it
        await until(() => app.get_windows().includes(global.display.focus_window), 10000);
        // the hidden overview kept the stage's key focus (its ControlsManager), and the keys went to it, not to the
        // window, until a first tap: let go of it, as activating a window does
        global.stage.set_key_focus(null);
        return JSON.stringify({app: app.get_id(), name: app.get_name(), windows: app.get_n_windows()});
    },
    Find: async needle => JSON.stringify(find(needle)),
    async Unlock() {
        Main.screenShield.deactivate(false);
        await until(() => !Main.screenShield.locked, 10000);
    },
    async Lock() {
        Main.screenShield.lock(false);
        await until(() => Main.screenShield.locked, 10000);
    },
    async Eval(code) {
        const fn = new AsyncFunction('Main', 'global', 'Clutter', 'Gio', 'GLib', 'Meta', 'Shell', 'St', 'sleep', 'until',
            code.includes('return') ? code : `return (${code});`);
        const value = await fn(Main, global, Clutter, Gio, GLib, Meta, Shell, St, sleep, until);
        try {
            return JSON.stringify(value ?? null);
        } catch {
            return JSON.stringify(String(value));
        }
    },
};

// every method as <Name>Async: the reply waits for the gesture, the screenshot, the app's first window
const impl = {};
const voids = new Set(['Tap', 'LongPress', 'Swipe', 'Click', 'Scroll', 'Type', 'Key', 'Unlock', 'Lock']);
for (const [name, method] of Object.entries(methods)) {
    impl[`${name}Async`] = (params, invocation) => {
        method(...params).then(value => {
            invocation.return_value(voids.has(name) ? null : new GLib.Variant('(s)', [value]));
        }).catch(e => {
            invocation.return_dbus_error('org.atoll.Sim.Error', `${e.message}`);
        });
    };
}

let exported = null;
export function init() {
    exported = Gio.DBusExportedObject.wrapJSObject(IFACE, impl);
    exported.export(Gio.DBus.session, '/org/atoll/Sim');
    Gio.bus_own_name_on_connection(Gio.DBus.session, 'org.atoll.Sim', Gio.BusNameOwnerFlags.NONE,
        () => console.log('atoll-sim: org.atoll.Sim ready'), () => console.log('atoll-sim: cannot own org.atoll.Sim'));
    // the startup may complete before or after this: wait for it, whichever
    GLib.timeout_add(GLib.PRIORITY_DEFAULT, 100, () => {
        if (Main.layoutManager._startingUp)
            return GLib.SOURCE_CONTINUE;
        run();
        return GLib.SOURCE_REMOVE;
    });
}

// The devkit's window is a remote-desktop session of this shell, and the top bar's screen-sharing button stops every
// such session: one click on it closed the window, and the shell ended with it. In a window that button is hidden.
function keepTheWindow() {
    const indicator = Main.panel.statusArea.screenSharing;
    if (!indicator)
        return;
    indicator._stopSharing = () => {};
    indicator._sync = () => indicator.hide();
    indicator._sync();
}

// GNOME Shell's scripting.js calls run() once the startup is complete, and ends the shell when it returns (51.1 does):
// it never returns, the simulator serves until it is stopped
export function run() {
    if (!ready) {
        ready = true;
        // the devices made now, not at their first use: a new keyboard's first key never reached the app ('ouch' for
        // 'touch' typed into Console), the seat only then passing the keyboard on to the client
        touch();
        keyboard();
        pointer();
        if (GLib.getenv('SIM_WINDOW') === '1')
            keepTheWindow();
        console.log('atoll-sim: the shell has started');
        if (GLib.getenv('ATOLL_SIM_UNLOCK') === '1')
            methods.Unlock().catch(logError);
    }
    return new Promise(() => {});
}
