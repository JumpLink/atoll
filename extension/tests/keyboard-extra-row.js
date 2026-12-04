// The keyboard's extra keys (Esc, Tab, Ctrl, Alt, the arrows), in a headless GNOME Shell of the test's own
// (keyboard-extra-row.sh runs it as the shell's automation script): the extension's keyboard swapped in, a window of
// the test's own (keyboard-extra-row-client.js) with a terminal's field (input purpose TERMINAL) and a plain one, a
// virtual touchscreen, and real turns of the screen (DisplayConfig's ApplyMonitorsConfig, as rotation.js turns it).
// The monitor is OSK_MONITOR (default 1080x2280) at OSK_SCALE (default 3: a phone; 1600x2560 at 2 is a tablet). The
// test's HOME is its own: nothing it types reaches anyone's learnt words.
//
//   S  the setting: 'auto' is off on a phone and on on a tablet; 'on' and 'off' override it either way, and the
//      keyboard follows a change at once, open or not
//   F  the row is the terminal field's and never the plain one's: the same field gives the same keyboard every time
//      (20 times each way, the keyboard staying up and closed between), and the keyboard is as high either way
//   K  the keys: Esc, Tab and the arrows sent as keys; Ctrl and Alt on for the next key only, of the row or of the
//      keyboard, shown on; held, locked on until tapped off; an arrow held repeats; the keyboard closed, all off
//   A  the row is the keyboard's: at every frame of an opening and a closing it is on the keys' top edge, drawn
//      exactly while they are, and it leaves with them
//   R  turned portrait > landscape > portrait with the keyboard up, the row is across the new width on the keys in the
//      frame the keys change, and the keyboard is laid out once per turn; closed or opened while turning, it ends
//      closed or open, the row with it
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {SizeClass} from 'resource:///org/gnome/shell/ui/layout.js';

import {standInForTheMobileShell} from './keyboard-standin.js';

const DIR = GLib.path_get_dirname(GLib.filename_from_uri(import.meta.url)[0]);
const SCALE = Number(GLib.getenv('OSK_SCALE') ?? '3');
const ONLY = GLib.getenv('OSK_ONLY');
const REPEAT = Number(GLib.getenv('OSK_REPEAT') ?? '20');
let failures = 0;
const say = (...a) => print('TEST', ...a);
function check(name, ok, detail = '') {
    say(ok ? 'PASS' : 'FAIL', name, detail);
    if (!ok)
        failures++;
}
const sleep = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));
// TEST_SLOW: every wait for the shell or the app this many times longer (an emulated arm64 shell, under load)
const SLOW = Number(GLib.getenv('TEST_SLOW') ?? '1');
async function until(cond, ms) {
    const end = Date.now() + ms * SLOW;
    while (Date.now() < end) {
        if (cond())
            return true;
        await sleep(50);
    }
    return cond();
}
// the stage drawn once more (and a frame later)
const frame = () => new Promise(resolve => {
    const laters = global.compositor.get_laters();
    laters.add(Meta.LaterType.BEFORE_REDRAW, () => {
        const id = global.stage.connect('after-paint', () => {
            global.stage.disconnect(id);
            resolve();
        });
        global.stage.queue_redraw();
        return GLib.SOURCE_REMOVE;
    });
});

function spawnClient(appId) {
    const lines = [];
    const launcher = new Gio.SubprocessLauncher({
        flags: Gio.SubprocessFlags.STDIN_PIPE | Gio.SubprocessFlags.STDOUT_PIPE,
    });
    launcher.setenv('GDK_DEBUG', 'no-portals', true);
    launcher.setenv('GSK_RENDERER', 'cairo', true);
    launcher.setenv('GTK_A11Y', 'none', true);
    const proc = launcher.spawnv(['gjs', '-m', `${DIR}/keyboard-extra-row-client.js`, appId]);
    const out = new Gio.DataInputStream({base_stream: proc.get_stdout_pipe()});
    const read = () => out.read_line_async(GLib.PRIORITY_DEFAULT, null, (stream, res) => {
        const [line] = stream.read_line_finish_utf8(res);
        if (line === null)
            return;
        lines.push(line);
        read();
    });
    read();
    return {
        proc, lines,
        send: cmd => proc.get_stdin_pipe().write_all(new TextEncoder().encode(`${cmd}\n`), null),
    };
}

const keyboard = () => Main.keyboard._keyboard;
function drawn() {
    const k = keyboard();
    return !!k && Main.layoutManager.keyboardBox.visible && k.mapped && k.opacity > 0 &&
        k.translation_y < k.height - 1;
}

let touch = null;
const now = () => GLib.get_monotonic_time();
const finger = () => (touch ??= global.stage.context.get_backend().get_default_seat()
    .create_virtual_device(Clutter.InputDeviceType.TOUCHSCREEN_DEVICE));
// a finger down for ms and lifted; with no ms, a tap of 60 ms by the events' times, down and up at once (a shell slower
// than the tap, emulated, under load, ran a long press's timer between them and took the tap for a hold)
async function tap(x, y, ms = 0) {
    finger().notify_touch_down(now() - (ms ? 0 : 60000), 0, x, y);
    if (ms)
        await sleep(ms);
    touch.notify_touch_up(now(), 0);
}

Gio._promisify(Gio.DBusConnection.prototype, 'call', 'call_finish');
const displayConfig = (method, args) => Gio.DBus.session.call('org.gnome.Mutter.DisplayConfig',
    '/org/gnome/Mutter/DisplayConfig', 'org.gnome.Mutter.DisplayConfig', method, args, null, Gio.DBusCallFlags.NONE,
    -1, null);
// the headless monitor at OSK_SCALE, turned to @transform (0 upright, 1 a quarter turn)
async function turn(transform) {
    const state = await displayConfig('GetCurrentState', null);
    const serial = state.get_child_value(0).get_uint32();
    const [[[connector], modes]] = state.get_child_value(1).deepUnpack();
    const mode = modes.find(m => m[6]?.['is-current']?.deepUnpack()) ?? modes[0];
    const config = GLib.Variant.parse(null, `(uint32 ${serial}, uint32 1, [(0, 0, ${SCALE.toFixed(1)}, ` +
        `uint32 ${transform}, true, [('${connector}', '${mode[0]}', @a{sv} {})])], @a{sv} {})`, null, null);
    await displayConfig('ApplyMonitorsConfig', config);
}

export async function run() {
    await sleep(1000);
    new Gio.Settings({schema_id: 'org.gnome.desktop.a11y.applications'}).set_boolean('screen-keyboard-enabled', true);
    const shell = new Gio.Settings({schema_id: 'vibeos.Shell'});
    shell.set_string('keyboard', 'vibeos');
    await turn(0);
    await sleep(500);
    const units = await import(`file://${DIR}/ext/units.js`);
    units.geometry.start();
    const kb = await import(`file://${DIR}/ext/keyboard/keyboard.js`);
    standInForTheMobileShell();
    const swap = new kb.KeyboardSwap();
    // the mobile shell's own home bar and its strut taken away, as navigation.js takes them on a VibeOS phone (left,
    // the work area changes as the keyboard comes and goes, and every maximized window with it)
    const homeBar = Main.layoutManager.bottomPanelBox ?? null;
    if (homeBar) {
        say('INFO', `the mobile shell's home bar taken away (${homeBar.height} px)`);
        Main.layoutManager.untrackChrome(homeBar);
        homeBar.hide();
    }
    check('the extension\'s keyboard is in', swap.active && keyboard()?.constructor.name.includes('VibeosKeyboard'));
    const monitor = () => Main.layoutManager.primaryMonitor;
    const tablet = units.TABLET;
    // the touchscreen there from the start, as on a phone: the shell's size class (xsmall on a phone's screen) comes
    // with mutter's touch mode, which comes with the first touchscreen; a class that changed under the first checks
    // laid the shell out again there
    finger();
    await until(() => tablet || Main.layoutManager.size_class === SizeClass.XSMALL, 30000);
    say('INFO', `size class ${Main.layoutManager.size_class}`);
    say('INFO', `monitor ${monitor().width}x${monitor().height} at scale ${monitor().geometry_scale}: ` +
        `${tablet ? 'a tablet' : 'a phone'}`);

    const appId = 'test.vibeos.KeyboardRow';
    const client = spawnClient(appId);
    const tracker = Shell.WindowTracker.get_default();
    const appWindow = () => global.display.list_all_windows().find(w =>
        w.get_window_type() === Meta.WindowType.NORMAL &&
        (tracker.get_window_app(w)?.get_id() === `${appId}.desktop` || w.get_wm_class() === appId));
    // (the session starts in the overview, where no window's actor is mapped)
    await until(() => !!appWindow()?.get_compositor_private() && client.lines.includes('client up'), 120000);
    const win = appWindow();
    Main.overview.hide();
    await until(() => !Main.overview.visible, 10000);
    win.activate(global.get_current_time());
    win.maximize();
    await until(() => win.maximized_vertically, 10000);
    // (the overview's hiding and the focus it hands back done)
    await sleep(1500 * SLOW);
    global.force_animations = true;

    const k = () => keyboard();
    const rowShown = () => !!k()?._kbExtra?.visible && !k()._kbStrip.visible;
    const top = () => monitor().y + monitor().height - k().height;
    const where = actor => {
        const [x, y] = actor.get_transformed_position();
        const [w, h] = actor.get_transformed_size();
        return {x, y, w, h};
    };
    // the row's band, its height in the keyboard's view: the row's canvas is a whole number of logical pixels high and
    // reaches under the keys by up to one (the tablet turned: 89 pixels at 2, a 45-pixel canvas on a 44.5 band)
    const band = () => {
        const v = k()._kb?.view;
        return v ? v.m.strip / v.scale : 0;
    };
    const state = () => {
        const r = where(k()._kbExtra), keys = where(k()._kbKeys);
        return `open=${!!Main.keyboard.visible} drawn=${drawn()} row=${rowShown()} purpose=${k()._kb.purpose} ` +
            `setting=${shell.get_string('keyboard-extra-keys')} kb.h=${k().height} ` +
            `kb.ty=${k().translation_y.toFixed(1)} ` +
            `row=${r.x.toFixed(0)},${r.y.toFixed(1)} ${r.w.toFixed(0)}x${r.h.toFixed(1)} keys.y=${keys.y.toFixed(1)} ` +
            `monitor=${monitor().width}x${monitor().height}`;
    };
    const settled = async () => {
        await until(() => !k()?.get_transition('translation-y'), 5000);
        await sleep(300 * SLOW);
    };
    // the field takes the focus and the keyboard opens for it (the stock shell's input method has the focus whenever
    // the window has, so the touch-focus opening sees no field take it: open() as a tap would)
    const focused = () => client.lines.filter(l => l.startsWith('field ')).at(-1)?.split(' ')[1];
    const focus = async name => {
        const n = client.lines.length;
        client.send(`focus-${name}`);
        if (focused() !== name)
            await until(() => client.lines.slice(n).includes(`field ${name} has the focus`), 10000);
        await until(() => k()._kb.purpose === (name === 'terminal' ? Clutter.InputContentPurpose.TERMINAL
            : Clutter.InputContentPurpose.NORMAL), 5000);
        await sleep(100 * SLOW);
    };
    // opened as a tap on the field opens it; again, said in the log, where it closed as it opened (seen at the desk
    // right after the app set the field's text, with no tap: the row was not up for the keys' checks)
    const open = async () => {
        for (let i = 0; i < 3; i++) {
            if (i > 0)
                say('INFO', `the keyboard closed as it opened, opened again: ${state()}`);
            k()._setFocusWindow(win);
            Main.keyboard.open(Main.layoutManager.primaryIndex);
            if (await until(() => Main.keyboard.visible && drawn(), 5000)) {
                await settled();
                if (Main.keyboard.visible)
                    return;
            }
        }
    };
    const close = async () => {
        kb.dismissKeyboard();
        await until(() => !Main.keyboard.visible && !Main.layoutManager.keyboardBox.visible, 5000);
        await sleep(200 * SLOW);
    };
    // the row on the keys' top edge, across the keyboard, and the keyboard on the monitor's bottom edge
    const inPlace = () => {
        const r = where(k()._kbExtra), keys = where(k()._kbKeys), whole = where(k());
        const m = monitor();
        return Math.abs(r.y + band() - keys.y) < 0.5 && Math.abs(r.y - whole.y) < 0.5 && Math.abs(r.w - m.width) < 0.5 &&
            Math.abs(whole.y + whole.h - (m.y + m.height)) < 0.5;
    };

    // S
    if (!ONLY || ONLY === 'S') {
        shell.reset('keyboard-extra-keys');
        check(`S: 'auto' is ${tablet ? 'on on a tablet' : 'off on a phone'}`, kb.extraKeysOn() === tablet);
        await focus('terminal');
        await open();
        check(`S: the terminal's field ${tablet ? 'has' : 'has no'} row by default`, rowShown() === tablet, state());
        const height = k().height;
        shell.set_string('keyboard-extra-keys', tablet ? 'off' : 'on');
        await frame();
        check(`S: turned ${tablet ? 'off' : 'on'} with the keyboard up: at once, the keyboard as high`,
            rowShown() === !tablet && k().height === height, state());
        await close();
        shell.set_string('keyboard-extra-keys', tablet ? 'on' : 'off');
        await open();
        check(`S: turned ${tablet ? 'on' : 'off'} while closed: so when it opens`, rowShown() === tablet, state());
        await close();
    }

    shell.set_string('keyboard-extra-keys', 'on');

    // F
    if (!ONLY || ONLY === 'F') {
        let wrong = 0, heights = new Set();
        for (let i = 0; i < REPEAT; i++) {
            await focus('terminal');
            if (i % 2 === 0)
                await open();
            if (!rowShown() || !inPlace()) {
                wrong++;
                say('INFO', `F: ${i}, the terminal's field: ${state()}`);
            }
            heights.add(k().height);
            await focus('plain');
            if (rowShown()) {
                wrong++;
                say('INFO', `F: ${i}, the plain field: ${state()}`);
            }
            heights.add(k().height);
            if (i % 2 === 1)
                await close();
        }
        check(`F: ${REPEAT} times each way, the terminal's field has the row and the plain one has not`, wrong === 0,
            `${wrong} wrong; ${state()}`);
        check('F: the keyboard is as high either way', heights.size === 1, [...heights].join(' '));
        await close();
    }

    // K
    if (!ONLY || ONLY === 'K') {
        client.send('clear');
        await sleep(300 * SLOW);
        await focus('terminal');
        await open();
        check('K: the keyboard open, the row on it', Main.keyboard.visible && drawn() && rowShown(), state());
        // what reaches the row, for a check that went wrong
        const events = [];
        const proto = Object.getPrototypeOf(k());
        const onExtra = proto._onExtraEvent;
        proto._onExtraEvent = function (event) {
            events.push(`${event.type()}@${event.get_coords().map(c => c.toFixed(0)).join(',')}`);
            return onExtra.call(this, event);
        };
        const heard = () => {
            const out = events.join(' ');
            events.length = 0;
            return `row heard: ${out || 'nothing'}; on=${[...k()._kb.extraOn]} locked=${[...k()._kb.extraLocked]}; ` +
                state();
        };
        const v = () => k()._kb.view;
        const extraAt = i => {
            const r = where(k()._kbExtra), place = v().extraKeys[i];
            return [r.x + (v().m.insetLeft + place.x + place.w / 2) / v().scale, r.y + r.h / 2];
        };
        const letterAt = l => {
            const keys = where(k()._kbKeys);
            for (const row of v().rows) {
                const key = row.keys.find(x => x.key.l === l);
                if (key) {
                    return [keys.x + (v().m.insetLeft + key.x + key.w / 2) / v().scale,
                        keys.y + (key.y + key.h / 2) / v().scale];
                }
            }
            return null;
        };
        const [ESC, TAB, CTRL, ALT, LEFT, UP, DOWN, RIGHT] = [0, 1, 2, 3, 4, 5, 6, 7];
        let mark = client.lines.length;
        // what the window was sent since the last look: `n` lines of it awaited, and a moment for any more
        const seen = () => client.lines.slice(mark).filter(l => l.startsWith('key ') || l.startsWith('text terminal'));
        const since = async (n = 1) => {
            await until(() => seen().length >= n, 3000);
            await sleep(300 * SLOW);
            const out = seen();
            mark = client.lines.length;
            return out.join(', ');
        };
        const press = async i => {
            await tap(...extraAt(i));
            await sleep(150 * SLOW);
        };
        const type = async l => {
            await tap(...letterAt(l));
            await sleep(150 * SLOW);
        };
        await press(ESC);
        await press(TAB);
        await press(UP);
        await press(LEFT);
        let s = await since(4);
        check('K: Esc, Tab, ↑ and ← sent as keys', s === 'key Escape -, key Tab -, key Up -, key Left -',
            `${s}; ${heard()}`);
        await press(CTRL);
        check('K: Ctrl on, and shown on', k()._kb.extraOn.has(CTRL) && !k()._kb.extraLocked.has(CTRL), heard());
        await type('c');
        s = await since();
        check('K: Ctrl, then c on the keyboard: Ctrl+c', s === 'key c ctrl', s);
        check('K: and Ctrl went off', k()._kb.extraOn.size === 0);
        await type('c');
        s = await since();
        check('K: the next c is typed as it is', s === 'text terminal "c"', s);
        await press(ALT);
        await type('x');
        s = await since();
        check('K: Alt, then x: Alt+x', s === 'key x alt', s);
        await press(CTRL);
        await press(RIGHT);
        s = await since();
        check('K: Ctrl, then → of the row: Ctrl+Right', s === 'key Right ctrl', s);
        await press(CTRL);
        await press(CTRL);
        check('K: Ctrl tapped twice is off', k()._kb.extraOn.size === 0 && k()._kb.extraLocked.size === 0);
        await tap(...extraAt(CTRL), 800);
        await sleep(150 * SLOW);
        check('K: Ctrl held: locked on', k()._kb.extraLocked.has(CTRL), heard());
        await type('a');
        await press(UP);
        s = await since(2);
        check('K: locked, for every key', s === 'key a ctrl, key Up ctrl', s);
        await press(CTRL);
        await type('d');
        s = await since();
        check('K: a tap puts the lock off', s === 'text terminal "cd"', s);
        finger().notify_touch_down(now(), 0, ...extraAt(DOWN));
        await sleep(1000);
        touch.notify_touch_up(now(), 0);
        s = await since(3);
        const downs = s.split(', ').filter(x => x === 'key Down -').length;
        check('K: ↓ held repeats', downs >= 3 && s.split(', ').every(x => x === 'key Down -'), `${downs} Down`);
        await press(ALT);
        await close();
        check('K: the keyboard closed: Alt off', k()._kb.extraOn.size === 0 && k()._kb.extraLocked.size === 0);
        proto._onExtraEvent = onExtra;
    }

    // A
    if (!ONLY || ONLY === 'A') {
        await focus('terminal');
        let frames = 0, off = 0, apart = 0, after = 0;
        const sample = () => {
            if (!k())
                return;
            const r = where(k()._kbExtra), keys = where(k()._kbKeys), whole = where(k());
            frames++;
            // on the keys' top edge, and at the keyboard's own: where its slide has it in this frame
            if (Math.abs(r.y + band() - keys.y) > 0.5 || Math.abs(r.y - whole.y) > 0.5)
                off++;
            // the row drawn exactly while the keys are
            if (k()._kbExtra.visible !== true || k()._kbExtra.mapped !== k()._kbKeys.mapped)
                apart++;
            if (!drawn() && Main.layoutManager.keyboardBox.visible && r.y < monitor().y + monitor().height - 0.5 &&
                !k().get_transition('translation-y'))
                after++;
        };
        const id = global.stage.connect('after-paint', sample);
        for (let i = 0; i < 3; i++) {
            await open();
            await close();
        }
        global.stage.disconnect(id);
        check('A: at every frame of 3 openings and closings the row is on the keys\' top edge', frames > 0 && off === 0,
            `${off} of ${frames} frames off`);
        check('A: drawn exactly while the keys are', apart === 0, `${apart} frames apart`);
        check('A: nothing of it left on the screen after the keys went', after === 0, `${after} frames`);
    }

    // R
    if (!ONLY || ONLY === 'R') {
        await focus('terminal');
        await open();
        const layouts = [];
        const id = k().connect('notify::height', () => layouts.push(k().height));
        for (const [transform, name] of [[1, 'landscape'], [0, 'portrait'], [1, 'landscape'], [0, 'portrait']]) {
            layouts.length = 0;
            const changed = new Promise(resolve => {
                const m = Main.layoutManager.connect('monitors-changed', () => {
                    Main.layoutManager.disconnect(m);
                    resolve();
                });
            });
            await turn(transform);
            await changed;
            // the first frame after the turn: the keys and the row in their new places already
            await frame();
            const first = inPlace() && rowShown();
            const firstState = state();
            await sleep(1500 * SLOW);
            check(`R: turned to ${name}, the row on the keys across the new width in the first frame`, first,
                firstState);
            check(`R: ${name}: still there once it settled`, inPlace() && rowShown() && Main.keyboard.visible, state());
            check(`R: ${name}: the keyboard laid out once`, layouts.length <= 1, layouts.join(' '));
        }
        k().disconnect(id);
        // closed while turning: closed, nothing left; opened while turning: open, the row on the keys
        kb.dismissKeyboard();
        await sleep(40);
        await turn(1);
        await sleep(1500 * SLOW);
        check('R: closed while turning to landscape: closed, nothing left on the screen',
            !Main.keyboard.visible && !Main.layoutManager.keyboardBox.visible, state());
        k()._setFocusWindow(win);
        Main.keyboard.open(Main.layoutManager.primaryIndex);
        await sleep(40);
        await turn(0);
        await sleep(1500 * SLOW);
        check('R: opened while turning to portrait: open, the row on the keys', Main.keyboard.visible && drawn() &&
            inPlace() && rowShown(), state());
        await close();
    }

    client.proc.force_exit();
    swap.destroy();
    say(failures ? `FAILED ${failures}` : 'ALL PASSED');
    if (failures)
        throw new Error(`${failures} checks failed`);
}
