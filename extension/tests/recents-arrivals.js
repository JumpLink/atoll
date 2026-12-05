// A window that maps by itself while recents is up, and an Android app's close, on a copy of recents.js with
// stand-ins for GNOME Shell, mutter and the extension's other modules (recents-arrivals.sh). recents.js itself runs:
// its constructor, show(), its window-created handler and the card it makes, as the shell runs them.
//
//   by itself   a window that maps while recents is shown becomes a card in front, minimized without the effect,
//               never activated; recents stays, and the card that was in the middle stays there
//   app later   its app is the one it has once its first requests are in (an xdg toplevel's window is made before
//               its app id is set), not the none it had at window-created
//   call        a window of an app that shows over the lock screen (an incoming call) makes recents go at once, and
//               is left to show
//   dialog      a dialog, the launcher: no card, not minimized, recents stays
//   finger      under a finger: minimized at once, a card only after the finger is up
//   settling    before recents is shown (the swipe settling): left alone, as before
//   gone        a window gone before it is looked at: nothing
//   android     an Android app's card swiped away: its window is asked to close and never SIGKILLed (its client is
//               the composer of every Android app); a native app's still is, after KILL_MS
import GLib from 'gi://GLib';
import System from 'system';

const dir = ARGV[0];
let failures = 0;
function check(name, ok, detail = '') {
    print(ok ? 'PASS' : 'FAIL', name, detail);
    if (!ok)
        failures++;
}

// ---- the stand-ins, written beside the copy of recents.js -----------------------------------------------------------

const write = (name, text) => GLib.file_set_contents(`${dir}/${name}`, text);

// anything at all: callable, constructible, every property itself, 0 as a number, an empty iterable
write('dummy.js', `
export const dummy = new Proxy(function () {}, {
    get(t, k) {
        if (k === 'prototype')
            return t.prototype;
        if (k === Symbol.toPrimitive)
            return () => 0;
        if (k === Symbol.iterator)
            return function* () {};
        if (k === 'then')
            return undefined;
        return dummy;
    },
    apply: () => dummy,
    construct: () => dummy,
    set: () => true,
});
// an object with these properties, and the dummy for every other
export const withDummy = o => new Proxy(o, {get: (t, k) => (k in t ? t[k] : k === 'then' ? undefined : dummy)});
export default dummy;
`);

// what the test reads back
write('state.js', `
export const state = {spawned: [], skipped: [], modal: 0, views: []};
`);

// an actor that keeps its children and the restacks asked of it
write('actor.js', `
import {dummy} from './dummy.js';
export class FakeActor {
    constructor(props = {}) {
        Object.assign(this, {props, children: [], restacks: [], destroyed: false});
        return new Proxy(this, {get: (t, k) => (k in t ? t[k] : k === 'then' ? undefined : dummy)});
    }

    add_child(child) {
        this.children.push(child);
    }

    insert_child_above(child) {
        this.children.push(child);
    }

    set_child_above_sibling(child, sibling) {
        this.restacks.push([child, sibling]);
    }

    destroy() {
        this.destroyed = true;
    }
}
`);

write('gi-Clutter.js', `
import {withDummy} from './dummy.js';
import {FakeActor} from './actor.js';
export default withDummy({Actor: FakeActor, Clone: FakeActor});
`);
for (const m of ['St', 'GdkPixbuf'])
    write(`gi-${m}.js`, "import {dummy} from './dummy.js';\nexport default dummy;\n");
write('gi-Meta.js', "export default {WindowType: {NORMAL: 0, DIALOG: 3}, TabList: {NORMAL: 0}};\n");
write('gi-Shell.js', `
import {withDummy} from './dummy.js';
export default withDummy({
    WindowTracker: {get_default: () => ({get_window_app: win => win?.app ?? null})},
    ActionMode: {POPUP: 4},
});
`);
// Gio as it is, but for the processes it would start (appmem.py, kill): kept, never run
write('gi-Gio.js', `
import Gio from 'gi://Gio';
import {state} from './state.js';
const Subprocess = {
    new(argv) {
        state.spawned.push(argv);
        return {communicate_utf8_async() {}};
    },
};
export default new Proxy(Gio, {get: (t, k) => (k === 'Subprocess' ? Subprocess : t[k])});
`);
write('main.js', `
import {FakeActor} from './actor.js';
import {state} from './state.js';
export const layoutManager = {primaryMonitor: {x: 0, y: 0, width: 360, height: 760}, primaryIndex: 0,
    uiGroup: new FakeActor()};
export const wm = {skipNextEffect: actor => state.skipped.push(actor)};
export const pushModal = () => ++state.modal;
export const popModal = () => state.modal--;
`);

// the extension's own modules: each name recents.js imports, the dummy unless the test needs it to be something
const OWN = {
    'task.js': `
import {state} from './state.js';
export const SCREEN_W = 1080, SCREEN_H = 2280, TASK = [198, 446, 882, 1890], TASK_W = 684, TASK_CORNER_R = 72;
export const NAV_GESTURE_H = 72, TASK_PIVOT = [540, 1168];
export const clamp = (v, lo, hi) => Math.min(Math.max(v, lo), hi);
export const lerp = (a, b, t) => a + (b - a) * t;
export class TaskView {
    constructor(win, scale, parent) {
        Object.assign(this, {win, scale, parent, root: {view: win.name}, rect: [0, 0, 0, 0], destroyed: false});
        state.views.push(this);
    }

    place() {}

    windowTop() {
        return 0;
    }

    fit() {}

    destroy() {
        this.destroyed = true;
    }
}
`,
    'units.js': `
export const TABLET = false;
export const geometry = {connect() {}, connectObject() {}, disconnectObject() {}};
`,
    'whenlocked.js': 'export const showsWhenLocked = win => !!win.whenLocked;\n',
    'l10n.js': 'export const _ = s => s, pgettext = (_c, s) => s, formatNumber = n => `${n}`;\n',
    'haptics.js': 'export const TICK = [], vibrate = () => {};\n',
    'icondata.js': 'export const ICONS = {};\n',
    'l3icondata.js': 'export const ICONS = {};\n',
};
const source = new TextDecoder().decode(GLib.file_get_contents(`${dir}/recents.js`)[1]);
for (const [, names, file] of source.matchAll(/^import\s*\{([^}]*)\}\s*from\s*'\.\/([\w-]+\.js)';/gms)) {
    const own = OWN[file] ?? '';
    const given = new Set([...own.matchAll(/export (?:const|class) (\w+)|, (\w+) =/g)].map(m => m[1] ?? m[2]));
    const rest = names.split(',').map(n => n.trim().split(/\s+as\s+/)[0]).filter(n => n && !given.has(n));
    write(file, `import {dummy} from './dummy.js';\n${own}${rest.map(n => `export const ${n} = dummy;\n`).join('')}`);
}

// ---- mutter's stand-ins -------------------------------------------------------------------------------------------

const NORMAL = 0, DIALOG = 3;
class Signals {
    constructor() {
        this.handlers = [];
    }

    connectObject(...args) {
        const tracker = args.pop();
        for (let i = 0; i < args.length; i += 2)
            this.handlers.push({name: args[i], fn: args[i + 1], tracker});
    }

    disconnectObject(tracker) {
        this.handlers = this.handlers.filter(h => h.tracker !== tracker);
    }

    emit(name, ...args) {
        for (const h of [...this.handlers]) {
            if (h.name === name)
                h.fn(this, ...args);
        }
    }
}

const app = (id, name) => ({get_id: () => id, get_name: () => name, is_window_backed: () => false, get_icon: () => null});
const NOTES = app('org.example.Notes.desktop', 'Notes');
const MAIL = app('org.example.Mail.desktop', 'Mail');
const CLOCK = app('org.example.Clock.desktop', 'Clock');
const PHONE = app('org.example.Phone.desktop', 'Phone');
const PLAYER = app('waydroid.com.example.player.desktop', 'Player');

class Win extends Signals {
    constructor(name, {app: a = null, type = NORMAL, minimized = true, transient = null, whenLocked = false,
        wmClass = name, home = false} = {}) {
        super();
        Object.assign(this, {name, app: a, type, minimized, transient, whenLocked, wmClass, home,
            gone: false, minimizes: 0, activations: 0, deletes: 0, actor: {actor: name}});
        this.skip_taskbar = false;
    }

    get_window_type() {
        return this.type;
    }

    get_compositor_private() {
        return this.gone ? null : this.actor;
    }

    get_wm_class() {
        return this.wmClass;
    }

    get_pid() {
        return 999999;
    }

    get_transient_for() {
        return this.transient;
    }

    foreach_transient() {}

    get_frame_rect() {
        return {x: 0, y: 0, width: 360, height: 760};
    }

    minimize() {
        this.minimized = true;
        this.minimizes++;
    }

    activate() {
        this.activations++;
        this.minimized = false;
    }

    delete() {
        this.deletes++;
    }

    has_focus() {
        return false;
    }

    unmanage() {
        this.gone = true;
        this.emit('unmanaged');
    }
}

let windows = [];
const display = new Signals();
display.get_tab_list = () => windows.filter(w => !w.gone);
display.sort_windows_by_stacking = ws => ws;
globalThis.global = {display, window_group: {}, get_current_time: () => 1000};

const closed = [];
const nav = {
    scale: 3, locked: false, taskbar: null, icons: new Map(),
    home: {window: null, isHome: w => !!w.home, markHome() {}},
    isTask: w => !w.home && w.get_window_type() === NORMAL && !w.skip_taskbar && !w.get_transient_for(),
    // one screen: every task is the phone's (navigation.js isPhoneTask, screens.js)
    isPhoneTask(w) {
        return this.isTask(w);
    },
    launcherState() {}, statusBarOverApp() {}, watchBack() {},
    recentsClosed: r => closed.push(r),
};

const {Recents} = await import(`file://${dir}/recents.js`);
const {state} = await import(`file://${dir}/state.js`);
const PITCH = 732;

// the main loop run until @until() or @ms have passed
function run(ms, until = () => false) {
    const ctx = GLib.MainContext.default(), end = GLib.get_monotonic_time() + ms * 1000;
    while (!until() && GLib.get_monotonic_time() < end)
        ctx.iteration(false) || GLib.usleep(2000);
}

// recents opened from home over @wins (most recent first), settled and shown
function open(wins, {shown = true} = {}) {
    windows = wins;
    const r = new Recents(nav, null);
    if (shown)
        r.show();
    return r;
}

// ---- the cases ----------------------------------------------------------------------------------------------------

{
    const notes = new Win('notes', {app: NOTES}), mail = new Win('mail', {app: MAIL});
    const r = open([notes, mail]);
    r._scroll = PITCH;                  // looking at the older card, Mail
    const fresh = new Win('clock', {app: CLOCK, minimized: false});
    windows.push(fresh);
    display.emit('window-created', fresh);
    check('by itself: nothing before its first requests are in', r._tasks.length === 2 && !fresh.minimizes);
    run(200, () => r._tasks.length === 3);
    check('by itself: a card in front', r._tasks.length === 3 && r._tasks[0].win === fresh,
        `${r._tasks.map(t => t.win.name)}`);
    check('by itself: minimized, without the effect', fresh.minimized && state.skipped.includes(fresh.actor));
    check('by itself: never activated', fresh.activations === 0);
    check('by itself: recents stays', !closed.includes(r) && !r._destroyed && state.modal === 1);
    check('by itself: the card in the middle stays there', r._tasks[r._page()].win === mail, `page ${r._page()}`);
    check('by itself: stacked as the first card is', r.layer.restacks.some(([c, s]) => c === r._tasks[0].view.root &&
        s === r._scrim));
    fresh.unmanage();
    check('by itself: its card goes with its window', r._tasks.length === 2);
    r.destroy();
}

{
    const r = open([new Win('notes', {app: NOTES})]);
    const fresh = new Win('mail', {minimized: false});
    windows.push(fresh);
    display.emit('window-created', fresh);
    fresh.app = MAIL;                   // its app id, in the client's next request
    run(200, () => r._tasks.length === 2);
    check('app later: the card has the app it has by then', r._tasks[0]?.app === MAIL);
    r.destroy();
}

{
    const r = open([new Win('notes', {app: NOTES})]);
    const call = new Win('phone', {app: PHONE, minimized: false, whenLocked: true});
    windows.push(call);
    display.emit('window-created', call);
    run(200, () => closed.includes(r));
    check('call: recents goes at once', closed.includes(r) && state.modal === 0);
    check('call: left to show', !call.minimized && call.minimizes === 0);
}

{
    const notes = new Win('notes', {app: NOTES});
    const r = open([notes]);
    const dialog = new Win('picker', {app: NOTES, minimized: false, transient: notes});
    const launcher = new Win('launcher', {minimized: false, home: true});
    windows.push(dialog, launcher);
    display.emit('window-created', dialog);
    display.emit('window-created', launcher);
    run(150);
    check('dialog: no card', r._tasks.length === 1);
    check('dialog: not minimized', !dialog.minimizes && !launcher.minimizes);
    check('dialog: recents stays', !closed.includes(r));
    r.destroy();
}

{
    const r = open([new Win('notes', {app: NOTES})]);
    r._touch = {seq: 1};
    const fresh = new Win('mail', {app: MAIL, minimized: false});
    windows.push(fresh);
    display.emit('window-created', fresh);
    run(250);
    check('finger: minimized at once', fresh.minimized && fresh.minimizes === 1);
    check('finger: no card under the finger', r._tasks.length === 1);
    r._touch = null;
    run(500, () => r._tasks.length === 2);
    check('finger: a card once it is up', r._tasks.length === 2 && r._tasks[0].win === fresh);
    r.destroy();
}

{
    const r = open([new Win('notes', {app: NOTES})], {shown: false});
    const fresh = new Win('mail', {app: MAIL, minimized: false});
    windows.push(fresh);
    display.emit('window-created', fresh);
    run(150);
    check('settling: left alone', !fresh.minimizes && r._tasks.length === 1 && !closed.includes(r));
    r.destroy();
}

{
    const r = open([new Win('notes', {app: NOTES})]);
    const fresh = new Win('mail', {app: MAIL, minimized: false});
    windows.push(fresh);
    display.emit('window-created', fresh);
    fresh.gone = true;
    run(150);
    check('gone: nothing', r._tasks.length === 1 && !fresh.minimizes);
    r.destroy();
}

{
    const player = new Win('player', {app: PLAYER, wmClass: 'waydroid.com.example.player'});
    const notes = new Win('notes', {app: NOTES});
    const r = open([player, notes]);
    for (const task of [...r._tasks])
        r._close(task);
    check('android: both asked to close', player.deletes === 1 && notes.deletes === 1);
    run(5600);
    const kills = state.spawned.filter(argv => argv[0] === 'kill');
    check('android: never killed, the native app after KILL_MS', kills.length === 1 && kills[0][2] === '999999',
        JSON.stringify(kills));
    r.destroy();
}

System.exit(failures ? 1 : 0);
