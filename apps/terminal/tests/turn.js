// The Terminal's size against the keyboard and the screen turning, in a headless GNOME Shell of the test's own
// (touch.sh runs it as the shell's automation script, TOUCH_SCRIPT=turn.js): the extension's keyboard (its extra
// keys on, TURN_EXTRA=off for the strip) and its touch-focus opening, a Terminal of the test's own, and real turns of
// the screen (DisplayConfig's ApplyMonitorsConfig, as rotation.js turns it), TURN_CYCLES times (default 20):
//
//   shown               the keyboard opened by a tap
//   hidden              closed
//   turned, shown       turned to landscape with the keyboard up, then back to portrait
//   hidden while turning  closed, and turned to landscape before its slide is over
//   shown while turning   opened, and turned to portrait before its slide is over
//
// After each step, once it has settled (settled(): the window fitted to the screen as it is now and nothing moved for
// a quiet spell, however slow the shell), the terminal has exactly one size: what it had before the step when the
// screen did not turn (no resize at all), one new size when it turned (the window's new one, never one in between,
// and the terminal told the input method where its cursor went), and the same size every time for the same way up.
// Its grid fills the window the same way every time (the same leftover below and beside it), and its cursor's line
// (probe.py size: the last row) is where it can be seen: just over the keys while the keyboard is up, at the window's
// bottom while it is closed. The keyboard's extra keys are on the keys whenever it is up. Each placing of the window
// over the keys is logged with what it was worked out from, and the first cycle's steps and any wrong one are kept
// as screenshots.
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {SizeClass} from 'resource:///org/gnome/shell/ui/layout.js';

const DIR = GLib.path_get_dirname(GLib.filename_from_uri(import.meta.url)[0]);
const SCALE = Number(GLib.getenv('TOUCH_SCALE') ?? '3');
const CYCLES = Number(GLib.getenv('TURN_CYCLES') ?? '20');
const EXTRA = GLib.getenv('TURN_EXTRA') ?? 'on';
let failures = 0;
const say = (...a) => print('TEST', ...a);
function check(name, ok, detail = '') {
    if (!ok || GLib.getenv('TURN_VERBOSE'))
        say(ok ? 'PASS' : 'FAIL', name, detail);
    if (!ok)
        failures++;
    return ok;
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
function readFile(path) {
    try {
        return new TextDecoder().decode(GLib.file_get_contents(path)[1]);
    } catch {
        return '';
    }
}

// a screenshot into shots/ (touch.sh keeps them with TOUCH_SHOTS)
async function shot(name) {
    const stream = Gio.File.new_for_path(`${DIR}/shots/${name}.png`)
        .replace(null, false, Gio.FileCreateFlags.NONE, null);
    await new Promise(resolve => new Shell.Screenshot().screenshot(false, stream, (o, res) => {
        try {
            o.screenshot_finish(res);
        } catch (e) {
            say('INFO', 'shot failed', name, e.message);
        }
        stream.close(null);
        resolve();
    }));
}

const keyboard = () => Main.keyboard._keyboard;
function drawn() {
    const k = keyboard();
    return !!k && Main.layoutManager.keyboardBox.visible && k.mapped && k.opacity > 0 &&
        k.translation_y < k.height - 1;
}
const terminalFocused = () => Main.inputMethod.currentFocus !== null &&
    Main.inputMethod.content_purpose === Clutter.InputContentPurpose.TERMINAL;

let touch = null;
const now = () => GLib.get_monotonic_time();
const finger = () => (touch ??= global.stage.context.get_backend().get_default_seat()
    .create_virtual_device(Clutter.InputDeviceType.TOUCHSCREEN_DEVICE));
async function tap(x, y) {
    finger().notify_touch_down(now(), 0, x, y);
    await sleep(60);
    touch.notify_touch_up(now(), 0);
}

Gio._promisify(Gio.DBusConnection.prototype, 'call', 'call_finish');
const displayConfig = (method, args) => Gio.DBus.session.call('org.gnome.Mutter.DisplayConfig',
    '/org/gnome/Mutter/DisplayConfig', 'org.gnome.Mutter.DisplayConfig', method, args, null, Gio.DBusCallFlags.NONE,
    -1, null);
// the headless monitor at TOUCH_SCALE, turned to @transform (0 upright, 1 a quarter turn)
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
    const shellSettings = new Gio.Settings({schema_id: 'vibeos.Shell'});
    shellSettings.set_string('keyboard', 'vibeos');
    shellSettings.set_string('keyboard-extra-keys', EXTRA);
    await turn(0);
    await sleep(500);
    const units = await import(`file://${DIR}/ext/units.js`);
    units.geometry.start();
    const kb = await import(`file://${DIR}/ext/keyboard/keyboard.js`);
    const {TouchFocusKeyboard} = await import(`file://${DIR}/ext/oskfocus.js`);
    const swap = new kb.KeyboardSwap();
    const touchFocus = new TouchFocusKeyboard();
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
    say('INFO', `monitor ${monitor().width}x${monitor().height} at scale ${monitor().geometry_scale}: ` +
        `${units.TABLET ? 'a tablet' : 'a phone'}, extra keys ${EXTRA}, ${CYCLES} cycles`);

    // the last time anything the steps look at moved (settled() waits for a quiet spell), and the last time the stage
    // was painted (each such change asks for a frame, and the slide is worked out just before one)
    let stirred = GLib.get_monotonic_time(), painted = 0;
    const stir = () => {
        stirred = GLib.get_monotonic_time();
    };
    global.stage.connect('after-paint', () => {
        painted = GLib.get_monotonic_time();
    });
    // the text cursor's cell as mutter has it (the window unslid), and how many times the terminal told it
    let cursor = null, cursorMoves = 0;
    Main.inputMethod.connect('cursor-location-changed', (_im, rect) => {
        if (Number.isFinite(rect.get_y()) && Number.isFinite(rect.get_height())) {
            cursor = {x: rect.get_x(), y: rect.get_y(), width: rect.get_width(), height: rect.get_height()};
            cursorMoves++;
            stir();
            say('INFO', `t=${ms()} the terminal told its cursor: ${cursor.y}+${cursor.height}`);
        }
    });
    // what happened when, for a step that went wrong: the keyboard opened or closed, the app asked for it or not
    const t0 = GLib.get_monotonic_time();
    const ms = () => Math.round((GLib.get_monotonic_time() - t0) / 1000);
    Main.keyboard.connect('visibility-changed', () =>
        say('INFO', `t=${ms()} keyboard ${Main.keyboard.visible ? 'open' : 'closed'}`));
    Main.inputMethod.connect('input-panel-state', (_im, state) =>
        say('INFO', `t=${ms()} the app asks for the keyboard: ${['off', 'on', 'toggle'][state] ?? state}`));
    // the shell's size class (a phone's is xsmall, and only there are its windows' size changes not animated), and
    // each size change it animates
    const sizeClass = () => `size class ${Main.layoutManager.size_class}, single-window workspaces ` +
        `${Main.wm.workspaceTracker?.singleWindowWorkspaces}`;
    // the touchscreen there from the start, as on a phone: the shell's size class (xsmall on a phone's screen, where
    // windows are one to a workspace and their size changes are not animated) comes with mutter's touch mode, which
    // comes with the first touchscreen; a class that changed under the first steps laid the shell out again there
    finger();
    await until(() => units.TABLET || Main.layoutManager.size_class === SizeClass.XSMALL, 30000);
    say('INFO', sizeClass());
    Main.layoutManager.connect('notify::size-class', () => say('INFO', `t=${ms()} ${sizeClass()}`));
    global.window_manager.connect('size-change', (_wm, a, change) =>
        say('INFO', `t=${ms()} size change ${change} of ${a.meta_window?.get_title()}, slid ${a.translation_y}`));
    global.window_manager.connect('size-changed', (_wm, a) =>
        say('INFO', `t=${ms()} size changed: ${a.meta_window?.get_title()}, slid ${a.translation_y}` +
            `${a.__animationInfo ? ', animated by the shell' : ''}`));
    // every placing of the window over the keys, with what it was worked out from
    const proto = Object.getPrototypeOf(keyboard());
    const slideMove = proto._kbSlideMove;
    proto._kbSlideMove = function () {
        const m = Main.layoutManager.keyboardMonitor;
        const f = this._kbSlide?.window.get_frame_rect();
        const c = this._kbCursor;
        say('INFO', `t=${ms()} slide: monitor ${m ? `${m.width}x${m.height}` : 'none'} kb.h=${this.height} ` +
            `frame ${f ? `${f.y}+${f.height}` : '-'} cursor ${c ? `${c.y}+${c.height}` : '-'} ` +
            `${c && c.focus !== Main.inputMethod.currentFocus ? '(another field\'s)' : ''}` +
            `${c && c.window !== this._kbSlide?.window ? '(another window\'s)' : ''}`);
        return slideMove.call(this);
    };

    const launcher = new Gio.SubprocessLauncher({flags: Gio.SubprocessFlags.NONE});
    launcher.setenv('GDK_DEBUG', 'no-portals', true);
    launcher.setenv('GSK_RENDERER', 'cairo', true);
    launcher.setenv('GTK_A11Y', 'none', true);
    launcher.setenv('GSETTINGS_BACKEND', 'keyfile', true);
    launcher.set_cwd(GLib.get_home_dir());
    const proc = launcher.spawnv([readFile(`${DIR}/binary`).trim()]);
    const tracker = Shell.WindowTracker.get_default();
    const terminal = () => global.display.list_all_windows().find(w =>
        w.get_window_type() === Meta.WindowType.NORMAL &&
        tracker.get_window_app(w)?.get_id() === 'vibeos.Terminal.desktop');
    // (the session starts in the overview, where no window's actor is mapped)
    await until(() => !!terminal()?.get_compositor_private(), 300000);
    const win = terminal();
    Main.overview.hide();
    await until(() => !Main.overview.visible, 10000);
    global.stage.set_key_focus(null);
    win?.activate(global.get_current_time());
    await until(() => global.display.focus_window === win && terminalFocused(), 30000);
    check('the Terminal is up, its terminal focused, the input purpose TERMINAL', !!win &&
        global.display.focus_window === win && terminalFocused());
    win.maximize();
    await until(() => win.maximized_vertically, 10000);
    await sleep(2000);
    global.force_animations = true;
    const actor = win.get_compositor_private();
    win.connect('size-changed', stir);
    win.connect('position-changed', stir);
    actor.connect('notify::translation-y', stir);
    Main.keyboard.connect('visibility-changed', stir);
    global.display.connect('workareas-changed', stir);

    const log = `${DIR}/size.log`;
    Main.inputMethod.commit(`python3 ${DIR}/probe.py size ${log}\r`);
    await until(() => readFile(log).includes('READY'), 60000);
    await sleep(1500);
    const sizes = () => readFile(log).split('\n').filter(l => l.startsWith('SIZE')).map(l => l.slice(5));
    const frameText = r => `${r.x},${r.y} ${r.width}x${r.height}`;
    const kbTop = () => monitor().y + monitor().height - keyboard().height;
    const way = () => monitor().width > monitor().height ? 'landscape' : 'portrait';
    const rowOnKeys = () => {
        const k = keyboard();
        const [, ry] = k._kbExtra.get_transformed_position();
        const [, ky] = k._kbKeys.get_transformed_position();
        return k._kbExtra.visible && !k._kbStrip.visible && Math.abs(ry + k._kbExtra.height - ky) < 0.5;
    };
    // The step over: the window at its place for the monitor as it is now (the work area's, maximized), no slide
    // running or waiting for its frame, the stage painted since the last change, and nothing of it moved for a quiet
    // spell: the turn's resize, the program's redraw for it, the cursor the terminal tells after that and the slide
    // that follows it all come in that spell, however slow the shell and the app are (an emulated shell under load
    // took up to a minute for a resize, and up to 13 s on a tablet's screen for the frame that runs the slide after
    // the cursor's report). A step that never settles is checked as it is after QUIET_MAX_MS, and says why in the
    // log.
    const QUIET_MS = 2500 * SLOW, QUIET_MAX_MS = 180000;
    let lastSize = '';
    const settled = async () => {
        const end = GLib.get_monotonic_time() + QUIET_MAX_MS * 1000;
        const fitted = () => {
            const area = Main.layoutManager.getWorkAreaForMonitor(Main.layoutManager.primaryIndex);
            const r = win.get_frame_rect();
            return r.x === area.x && r.y === area.y && r.width === area.width && r.height === area.height;
        };
        while (GLib.get_monotonic_time() < end) {
            const size = sizes().at(-1) ?? '';
            if (size !== lastSize) {
                lastSize = size;
                stir();
            }
            const moving = !!keyboard()?.get_transition('translation-y') || !!actor.get_transition('translation-y') ||
                !!keyboard()?._kbSlide?.later || painted < stirred;
            if (!moving && fitted() && GLib.get_monotonic_time() - stirred >= QUIET_MS * 1000)
                return;
            await sleep(100);
        }
        const quiet = Math.round((GLib.get_monotonic_time() - stirred) / 1000);
        say('INFO', `t=${ms()} never settled: fitted ${fitted()}, ${quiet} ms since the last change, a slide ` +
            `${keyboard()?._kbSlide?.later ? 'waiting for a frame' : 'not waiting'}, painted ` +
            `${Math.round((GLib.get_monotonic_time() - painted) / 1000)} ms ago`);
    };
    const state = () => {
        const r = win.get_frame_rect();
        return `${way()} open=${!!Main.keyboard.visible} drawn=${drawn()} frame=${frameText(r)} ` +
            `slid=${actor.translation_y.toFixed(1)} kb.top=${keyboard() ? kbTop().toFixed(1) : '-'} ` +
            `cursor=${cursor ? `${cursor.x.toFixed(0)},${cursor.y.toFixed(1)} ${cursor.width.toFixed(1)}x` +
            `${cursor.height.toFixed(1)}` : '-'} size=${sizes().at(-1)} (${sizes().length} sizes)`;
    };

    const want = {};      // the size and the grid's leftover for each way up, the first time it was seen right
    const told = [];      // every size the program was told, step by step
    let steps = 0;
    let mark = sizes().length, moves = cursorMoves;
    // the step `what` over: the program told one new size when `turned`, none otherwise, and the terminal where it can
    // be seen, the keyboard `open` or not
    const step = async (what, turned, open) => {
        await settled();
        steps++;
        const all = sizes();
        const added = all.slice(mark);
        mark = all.length;
        told.push(`${what}: ${added.join(', ') || '-'}`);
        const name = `${steps} ${what}`;
        const s = state();
        let ok = check(`${name}: ${turned ? 'one new size' : 'no new size'}`,
            turned ? added.length === 1 : added.length === 0, `${added.join(', ') || 'none'}; ${s}`);
        // turned, the terminal tells where its cursor went (the program drew its screen again): the shell slides the
        // window from that
        if (turned) {
            ok &= check(`${name}: the terminal told the cursor's new place`, cursorMoves > moves,
                `${cursorMoves - moves} times; ${s}`);
        }
        moves = cursorMoves;
        const r = win.get_frame_rect();
        const [rows, columns] = all.at(-1).split(' ').map(Number);
        // what the grid leaves of the window, below it and beside it
        const below = Math.round(r.y + r.height - (cursor.y + cursor.height));
        const beside = Math.round(r.width - columns * cursor.width);
        const fills = below >= 0 && below < 2 * cursor.height && beside >= 0 && beside < 3 * cursor.width &&
            rows * cursor.height <= r.height;
        const w = way();
        if (fills)
            want[w] ??= {size: all.at(-1), below, beside, frame: frameText(r)};
        const first = want[w] ?? {size: all.at(-1), below, beside, frame: frameText(r)};
        ok &= check(`${name}: the ${w} size, as every time`, all.at(-1) === first.size && frameText(r) === first.frame,
            `${all.at(-1)} ${frameText(r)}, first ${first.size} ${first.frame}`);
        ok &= check(`${name}: the grid fills the window as every time`, fills && below === first.below &&
            beside === first.beside, `below ${below} beside ${beside}, first ${first.below} ${first.beside}`);
        const bottom = cursor.y + cursor.height + actor.translation_y;
        if (open) {
            ok &= check(`${name}: open, the cursor's line just over the keys`, Main.keyboard.visible && drawn() &&
                bottom <= kbTop() + 0.5 && bottom >= kbTop() - units.dp(8) - cursor.height, s);
            if (EXTRA === 'on')
                ok &= check(`${name}: the extra keys on the keys`, rowOnKeys(), s);
        } else {
            ok &= check(`${name}: closed, the window unslid, the cursor's line at its bottom`, !Main.keyboard.visible &&
                !Main.layoutManager.keyboardBox.visible && actor.translation_y === 0 &&
                bottom <= r.y + r.height + 0.5, s);
        }
        say('INFO', `${ok ? 'ok' : 'BAD'} ${name}: ${s}`);
        // the first cycle's steps, and any that went wrong, as pictures
        if (what.startsWith('c1 ') || !ok)
            await shot(`${String(steps).padStart(3, '0')}-${what.replace(/[^a-z0-9]+/gi, '-')}`);
        return ok;
    };
    // a tap opens it (the touch-focus opening); where the tap reaches the app too late, as the opening would
    const open = async () => {
        const r = win.get_frame_rect();
        await tap(r.x + r.width / 2, r.y + r.height / 3);
        if (!await until(() => Main.keyboard.visible, 2000)) {
            say('INFO', `t=${ms()} the tap did not open it: opened by hand`);
            keyboard()._setFocusWindow(win);
            Main.keyboard.open(Main.layoutManager.primaryIndex);
        }
        await until(() => Main.keyboard.visible && drawn(), 10000);
    };
    const close = () => kb.dismissKeyboard();

    await step('start', false, false);
    let bad = 0;
    for (let c = 1; c <= CYCLES; c++) {
        const before = failures;
        await open();
        await step(`c${c} shown`, false, true);
        close();
        await step(`c${c} hidden`, false, false);
        await open();
        await settled();
        await turn(1);
        await step(`c${c} shown, turned to landscape`, true, true);
        await turn(0);
        await step(`c${c} shown, turned to portrait`, true, true);
        close();
        await sleep(40);
        await turn(1);
        await step(`c${c} hidden while turning to landscape`, true, false);
        await open();
        // (open() waits for the keyboard to be drawn: well inside its 200 ms slide)
        await turn(0);
        await step(`c${c} shown while turning to portrait`, true, true);
        close();
        await step(`c${c} hidden`, false, false);
        if (failures > before)
            bad++;
    }
    say('INFO', `sizes told, step by step: ${told.join(' | ')}`);
    say(bad ? 'FAIL' : 'PASS', `${CYCLES} cycles of 7 steps: the terminal right after every one`,
        `${bad} cycles with a wrong step`);
    if (bad)
        failures++;
    say('INFO', `${steps} steps, ${bad} bad cycles`);

    proto._kbSlideMove = slideMove;
    proc.force_exit();
    touchFocus.destroy();
    swap.destroy();
    say(failures ? `FAILED ${failures}` : 'ALL PASSED');
    if (failures)
        throw new Error(`${failures} checks failed`);
}
