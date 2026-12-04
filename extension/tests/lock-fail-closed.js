// The phone's session fails closed (startcover.js), in a headless GNOME Shell of the test's own whose vibeos session
// mode starts the whole extension (lock-fail-closed.sh, which changes the extension's copy for LOCK_CASE, runs this as
// the shell's automation script). Every frame the shell paints until the test's own PIN is checked from the shell's
// first frame on: each shows the start cover (the stage's last child, over all of it, opaque) or the lock screen, and
// the touch and key grab is theirs. Then, by LOCK_CASE:
//   normal        the lock screen, the cover gone; the PIN pad (the lock screen swiped up) unlocks with 1234
//   slow          the same, the phone's UI built late: the stage shown before it, with the cover alone on it
//   never         no lock screen: the cover stays, and LOCK_DEADLINE_S after the start the session is asked to end
//                 (gnome-session's Logout, a stand-in's), the start counted as a failure
//   throw-build, throw-lock, throw-enable
//                 a throw in _build(), in the keyguard's lock(), in enable(): the same, at once; enable()'s leaves the
//                 extension in ERROR
//   docked        the docked desktop: no cover, no lock screen, GNOME's own desktop
// Pictures go to shots/ (LOCK_SHOTS in lock-fail-closed.sh keeps them).
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {ExtensionState} from 'resource:///org/gnome/shell/misc/extensionUtils.js';

const DIR = GLib.path_get_dirname(GLib.filename_from_uri(import.meta.url)[0]);
const CASE = GLib.getenv('LOCK_CASE') ?? 'normal';
const SLOW = Number(GLib.getenv('VIBEOS_TEST_SLOW') ?? '1');
const UUID = 'shell@vibeos';
const LOGOUTS = `${DIR}/logout.log`;
const FAILURES = GLib.build_filenamev([GLib.get_user_state_dir(), 'vibeos', 'start-failures']);

let failures = 0;
const say = (...a) => print('TEST', ...a);
function check(name, ok, detail = '') {
    say(ok ? 'PASS' : 'FAIL', name, detail);
    if (!ok)
        failures++;
}
const sleep = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms * SLOW, () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));
async function until(cond, ms) {
    const end = Date.now() + ms * SLOW;
    while (Date.now() < end) {
        if (cond())
            return true;
        await sleep(100);
    }
    return cond();
}

const t0 = GLib.get_monotonic_time();
const at = () => `${((GLib.get_monotonic_time() - t0) / 1e6).toFixed(1)} s`;
const extension = () => Main.extensionManager?.lookup(UUID) ?? null;
const ext = () => extension()?.stateObj ?? null;
const keyguard = () => ext()?._keyguard ?? null;
const cover = () => global.stage.get_children().find(a => a.name === 'vibeosStartCover') ?? null;

// the cover over everything: the stage's last child, mapped, opaque, over the whole stage
function coverShowing() {
    const c = cover();
    return !!c && c === global.stage.get_last_child() && c.mapped && c.opacity === 255 && c.x <= 0 && c.y <= 0 &&
        c.width >= global.stage.width && c.height >= global.stage.height;
}
const lockShowing = () => !!keyguard()?.showing && !!keyguard().actor.mapped && !keyguard().occludedBy;
// the grab is the cover's or the lock screen's
function grabbed() {
    const grab = global.stage.get_grab_actor();
    if (!grab)
        return false;
    if (grab === cover())
        return true;
    const k = keyguard()?.actor;
    return !!k && (grab === k || k.contains(grab));
}

async function shot(name) {
    const stream = Gio.File.new_for_path(`${DIR}/shots/${CASE}-${name}.png`)
        .replace(null, false, Gio.FileCreateFlags.NONE, null);
    await new Promise(resolve => new Shell.Screenshot().screenshot(false, stream, (o, res) => {
        try {
            o.screenshot_finish(res);
        } catch (e) {
            say('INFO', 'no picture', name, e.message);
        }
        stream.close(null);
        resolve();
    }));
}

// every frame painted, from the first: what it showed
const frames = {all: 0, cover: 0, lock: 0, open: 0, ungrabbed: 0, first: null, firstOpen: null, coverGone: null,
    lockFirst: null, unlocking: false};
let lastShown = null;
function onFrame() {
    if (frames.unlocking)
        return;
    frames.all++;
    const c = coverShowing(), l = lockShowing();
    const shown = c ? 'cover' : l ? 'lock screen' : 'other';
    if (frames.all === 1) {
        frames.first = `${shown} at ${at()}`;
        say('INFO', `first frame: ${frames.first} (the startup ${Main.layoutManager._startupHeld ? '' : 'not '}held)`);
    }
    if (shown !== lastShown) {
        say('INFO', `${at()}: frame ${frames.all} shows ${shown}`);
        const name = `frame${frames.all}-${shown.replace(' ', '-')}`;
        GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
            shot(name);
            return GLib.SOURCE_REMOVE;
        });
        lastShown = shown;
    }
    if (c)
        frames.cover++;
    else if (l)
        frames.lock++;
    if (l && !frames.lockFirst)
        frames.lockFirst = at();
    if (!c && !l) {
        frames.open++;
        frames.firstOpen ??= `frame ${frames.all} at ${at()}`;
    }
    if ((c || l) && !grabbed())
        frames.ungrabbed++;
}

let started = false;
export function init() {
    global.stage.connect('after-paint', () => onFrame());
    // a startup that never completes runs nothing of this: said, and the shell ends
    GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, 300 * SLOW, () => {
        if (!started) {
            say('FAIL', `the startup never completed (${at()}): first frame ${frames.first}`);
            say('1 FAILED');
            Meta.exit(Meta.ExitCode.ERROR);
        }
        return GLib.SOURCE_REMOVE;
    });
}

function logouts() {
    try {
        return new TextDecoder().decode(GLib.file_get_contents(LOGOUTS)[1]).trim().split('\n').filter(l => l);
    } catch {
        return [];
    }
}

function failureCount() {
    try {
        return new TextDecoder().decode(GLib.file_get_contents(FAILURES)[1]).trim();
    } catch {
        return 'none';
    }
}

let device = null;
const now = () => GLib.get_monotonic_time();
function touchscreen() {
    device ??= global.stage.context.get_backend().get_default_seat()
        .create_virtual_device(Clutter.InputDeviceType.TOUCHSCREEN_DEVICE);
    return device;
}
function* actors(root) {
    for (const child of root.get_children()) {
        yield child;
        yield* actors(child);
    }
}
const named = (root, name) => [...actors(root)].find(a => a.name === name && a.mapped);
async function tap(actor) {
    const [x, y] = actor.get_transformed_position();
    const [w, h] = actor.get_transformed_size();
    touchscreen().notify_touch_down(now(), 0, x + w / 2, y + h / 2);
    await sleep(60);
    touchscreen().notify_touch_up(now(), 0);
    await sleep(300);
}
// a finger up the screen's middle, from 85 % of its height to 30 %
async function swipeUp() {
    const m = Main.layoutManager.primaryMonitor;
    const x = m.x + m.width / 2;
    const y0 = m.y + m.height * 0.85, y1 = m.y + m.height * 0.3;
    touchscreen().notify_touch_down(now(), 0, x, y0);
    for (let i = 1; i <= 8; i++) {
        await sleep(16);
        touchscreen().notify_touch_motion(now(), 0, x, y0 + (y1 - y0) * i / 8);
    }
    touchscreen().notify_touch_up(now(), 0);
}

async function unlockWithPin() {
    const k = keyguard();
    // a busy (emulated) shell can miss a swipe's motion: up to three
    let up = false, swipes = 0;
    await sleep(2000);
    while (!up && swipes < 3) {
        swipes++;
        await swipeUp();
        up = await until(() => k.bouncerShowing, 10000);
    }
    check('the lock screen swiped up: the PIN pad', up, `${swipes} swipe(s)`);
    if (!up) {
        checkFrames('all along');
        return;
    }
    await sleep(500);
    await shot('pin-pad');
    for (const digit of ['1', '2', '3', '4'])
        await tap(named(k.actor, digit));
    // every frame until the PIN is entered
    checkFrames('until the PIN');
    frames.unlocking = true;
    await tap(named(k.actor, 'enter'));
    const unlocked = await until(() => !k.showing, 30000);
    check('1234 entered: unlocked', unlocked);
    await sleep(1000);
    await shot('unlocked');
}

function checkFrames(what) {
    say('INFO', `frames until now: ${frames.all} (${frames.cover} the cover, ${frames.lock} the lock screen)`);
    check(`${what}: every frame showed the cover or the lock screen`, frames.all > 0 && frames.open === 0,
        frames.firstOpen ? `the first that did not: ${frames.firstOpen}` : `${frames.all} frames`);
    check(`${what}: the touch and key grab the cover's or the lock screen's in every one`, frames.ungrabbed === 0,
        `${frames.ungrabbed} without`);
}

export async function run() {
    started = true;
    say('INFO', `case ${CASE}; startup complete at ${at()}`);
    const state = () => extension()?.state;
    if (CASE === 'docked') {
        await sleep(2000);
        let asked = 'none';
        try {
            asked = new TextDecoder().decode(GLib.file_get_contents(`${LOGOUTS}.systemd`)[1]).trim();
        } catch {}
        say('INFO', `systemd asked for: ${asked}`);
        check('docked: no cover', !cover());
        check('docked: no lock screen', !keyguard() && !!ext()?._desktop, `desktop ${!!ext()?._desktop}`);
        check('docked: the extension active', state() === ExtensionState.ACTIVE, `state ${state()}`);
        check('docked: nobody asked to log out', logouts().length === 0);
        await shot('desktop');
    } else if (CASE === 'normal' || CASE === 'slow') {
        const locked = await until(() => lockShowing() && !cover() && !!frames.lockFirst, 300000);
        check('the lock screen up and on the screen, the cover gone', locked, `from ${frames.lockFirst}`);
        if (CASE === 'slow')
            check('slow: the stage shown with the cover alone, before the lock screen', frames.cover > 0);
        else
            check('normal: the first frame the lock screen', frames.first?.startsWith('lock screen'), frames.first);
        await shot('lock-screen');
        if (locked)
            await unlockWithPin();
        else
            checkFrames('all along');
        check('no restart asked for', logouts().length === 0, logouts().join(','));
        check('no failed start counted', ['none', ''].includes(failureCount()) || failureCount().endsWith(' 0'),
            failureCount());
    } else {
        const asked = await until(() => logouts().length > 0, 300000);
        check('the session asked to end (Logout, mode 2: no questions)', asked && logouts()[0] === '2',
            `${logouts().join(',')} at ${at()}`);
        await sleep(1000);
        check('the cover still up', coverShowing());
        check('no lock screen', !lockShowing());
        checkFrames('all along');
        check('the start counted: 1 in a row', / 1$/.test(failureCount()), failureCount());
        if (CASE === 'throw-enable')
            check('enable() threw: the extension in ERROR', state() === ExtensionState.ERROR, `state ${state()}`);
        await shot('restarting');
    }
    say(failures ? `${failures} FAILED` : 'ALL PASSED');
}
