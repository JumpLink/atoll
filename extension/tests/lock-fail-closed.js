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
//   after-prompt  as normal, then the S20's lockout (12-05): unlocked, the lock type changed (pattern, then PIN), an
//                 admin prompt's PIN wrong twice and the prompt cancelled, the phone asleep by its timeout and woken by
//                 the power key, and swiped up: the PIN pad on the screen (every key shown), and 1234 unlocks; then
//                 asleep and awake again with the PIN pad up, swiped up again, and the same
//   recovery      as normal, then the keyguard's way back from each bad state (keyguard.js): its bouncer destroyed
//                 under it, a swipe up makes it again; the S20's state (the bouncer said to be showing, none up, the
//                 lock screen faded, a finger left down) gone at the wake; a bouncer whose keys never come on the
//                 screen made again a second after; the lock type changed while locked, and while asleep: the bouncer
//                 there kept until the wake, the new one made then, and the pattern unlocks
//   tv            as normal with a TV beside the phone (a second virtual monitor, Meta-1), and the owner's rule for it
//                 (12-05, tvhold.js): on at the start, while locked, it is turned off; at the unlock it comes on with
//                 its launcher; unplugged and plugged in while unlocked, on and its launcher started at once; a lock
//                 with it on (the power key) is the phone's alone: black over the phone's panel, no grab, the TV and
//                 its launcher on; the power key wakes the phone to its lock screen, and 1234 unlocks it there;
//                 unplugged while locked, a whole lock again, and plugged in again (at another scale) off until the
//                 unlock, which gives it back at the mode and scale it came on with. A plug is the TV turned on and an
//                 unplug turned off (mutter's DisplayConfig): tvhold.js counts a display turned off as unplugged.
//                 Each time the TV's launcher starts, its first frame painted covers the whole TV.
//   broken        the extension does not load, so it puts up no cover: with the vibeos session mode's lockedStartup
//                 (patches/gnome-shell/0006), the shell never shows its stage, nothing is painted, and the session is
//                 asked to end; the startup never completes, so these checks run from init()
// With lockedStartup the late start (slow) shows no stage before its lock screen, the stage held hidden until then;
// without it the stage is shown after the 15 s hold, with the cover alone on it if the lock screen comes later than
// that, or the lock screen first if sooner (as in an emulated shell whose hold is stretched).
// The frames are recorded by lock-fail-closed-frames.js, which the extension's copy loads first. Pictures go to shots/
// (LOCK_SHOTS in lock-fail-closed.sh keeps them).
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {ExtensionState} from 'resource:///org/gnome/shell/misc/extensionUtils.js';

import {
    at, cover, coverShowing, extension, ext, frames, keyguard, lockShowing, say, shot, stageShownFirst,
} from './lock-fail-closed-frames.js';

const DIR = GLib.path_get_dirname(GLib.filename_from_uri(import.meta.url)[0]);
const CASE = GLib.getenv('LOCK_CASE') ?? 'normal';
const SLOW = Number(GLib.getenv('VIBEOS_TEST_SLOW') ?? '1');
const LOGOUTS = `${DIR}/logout.log`;
const FAILURES = GLib.build_filenamev([GLib.get_user_state_dir(), 'vibeos', 'start-failures']);

let failures = 0;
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

let started = false;
export function init() {
    // The frames are recorded from the extension's load on: a shell that showed its stage sooner (15 s without the
    // extension loaded) went unseen
    if (stageShownFirst() && CASE !== 'docked' && CASE !== 'broken') {
        say('FAIL', 'the stage shown before the extension loaded: its frames unseen (a busy desk; run it again)');
        say('1 FAILED');
        Meta.exit(Meta.ExitCode.ERROR);
        return;
    }
    // A busy (emulated) shell can complete its startup before this script is imported, and the shell, which runs run()
    // at 'startup-complete' once this script is imported, then runs nothing: run() runs from here
    if (!Main.layoutManager._startingUp && CASE !== 'broken') {
        GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
            run().catch(logError).finally(() => Meta.exit(Meta.ExitCode.SUCCESS));
            return GLib.SOURCE_REMOVE;
        });
    }
    if (CASE === 'broken')
        broken = brokenChecks();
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

// the PIN pad on the screen: every key mapped and drawn (its paint opacity), the bouncer's state saying so
function padShown(k) {
    const keys = [...'0123456789'].map(d => named(k.actor, d));
    return k.bouncerShowing && keys.every(key => key && key.get_paint_opacity() > 200);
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
    if (CASE === 'after-prompt')
        check('the PIN pad on the screen, every key drawn', await until(() => padShown(k), 5000));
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

// broken: the extension never enabled. The stage is never shown and the session is asked to end, or (a shell without
// lockedStartup) the stage shows the shell's own UI, unlocked, maybe before this script was imported
let broken = null;
async function brokenChecks() {
    const shown = () => frames.all > 0 || global.stage.visible;
    const ended = await until(() => logouts().length > 0 || shown(), 300000);
    await sleep(1000);
    const state = extension()?.state;
    say('INFO', `extension state ${state}; stage ${global.stage.visible ? 'shown' : 'hidden'}; frames ${frames.all}; ` +
        `first ${frames.first}; ${at()}`);
    if (shown())
        await shot('shown');
    check('broken: the extension not enabled (ERROR)', state === ExtensionState.ERROR, `state ${state}`);
    check('broken: the stage never shown, nothing painted', ended && !shown(),
        frames.first ? `first frame: ${frames.first}` : global.stage.visible ? 'the stage shown' : '');
    check('broken: the session asked to end (Logout, mode 2: no questions)', logouts()[0] === '2',
        `${logouts().join(',')} at ${at()}`);
    check('broken: the startup never completed', Main.layoutManager._startingUp);
    say(failures ? `${failures} FAILED` : 'ALL PASSED');
    Meta.exit(failures ? Meta.ExitCode.ERROR : Meta.ExitCode.SUCCESS);
}

// PolkitAgent.Session, a stand-in: the helper asks at once, the answers are kept
class Session {
    constructor() {
        this.responses = [];
        this._handlers = [];
    }

    connect(signal, handler) {
        this._handlers.push([signal, handler]);
        return this._handlers.length;
    }

    disconnect(id) {
        this._handlers[id - 1] = [null, null];
    }

    emit(signal, ...args) {
        for (const [s, h] of [...this._handlers]) {
            if (s === signal)
                h(this, ...args);
        }
    }

    initiate() {
        GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
            this.emit('request', 'Password: ', false);
            return GLib.SOURCE_REMOVE;
        });
    }

    response(text) {
        this.responses.push(text);
    }

    cancel() {}
}

// The S20 at 03:20-03:27 (12-05), in order, then the lock screen as the owner found it
async function afterPrompt() {
    const k = keyguard(), power = ext()._power;
    const dir = GLib.path_get_dirname(GLib.filename_from_uri(import.meta.url)[0]);
    const extdir = `${dir}/share/gnome-shell/extensions/shell@vibeos`;
    const {AuthFlow} = await import(`file://${extdir}/authflow.js`);
    const {ui} = await import(`file://${extdir}/authprompt.js`);
    // the lock type changed while unlocked: the bouncer made at the last lock goes, the next lock makes a PIN pad
    const shell = new Gio.Settings({schema_id: 'vibeos.Shell'});
    shell.set_string('lock-type', 'pattern');
    await sleep(300);
    shell.set_string('lock-type', 'pin');
    await sleep(300);
    // an admin prompt (Software's uninstall), a wrong PIN twice, cancelled
    const sessions = [];
    let done = null;
    const flow = new AuthFlow({secret: ext()._secret, keyguard: k, ui, user: 'user',
        session: () => {
            const session = new Session();
            sessions.push(session);
            return session;
        },
        complete: dismissed => (done = dismissed)});
    flow.initiate('org.freedesktop.packagekit.package-remove', 'Authentication is required to remove software',
        'package-x-generic', 'cookie', ['user']);
    const prompt = () => Main.layoutManager.modalDialogGroup.get_children()
        .find(a => a.name === 'vibeosAuthPrompt' && a.visible) ?? null;
    check('after-prompt: the admin prompt up', await until(() => !!prompt(), 5000));
    await sleep(1000);
    for (let i = 0; i < 2; i++) {
        await until(() => sessions.at(-1)?.responses.length === 0, 2000);
        for (const digit of ['5', '5', '5', '5'])
            await tap(named(prompt(), digit));
        await tap(named(prompt(), 'enter'));
        await until(() => sessions.at(-1).responses.length > 0, 3000);
        sessions.at(-1).emit('completed', false);
        await sleep(800);
    }
    check('after-prompt: two wrong, counted', ext()._secret.failures === 2, `${ext()._secret.failures}`);
    const cancel = [...actors(prompt())].find(a => a instanceof St.Button && a.accessible_name === 'Cancel');
    await tap(cancel);
    check('after-prompt: cancelled, the prompt gone', await until(() => done === true && !prompt(), 3000));
    flow.destroy();
    await sleep(2000);
    for (const round of ['first', 'second']) {
        power.goToSleep('timeout');
        await sleep(3000);
        power.wakeUp('power');
        await sleep(1500);
        await shot(`after-prompt-${round}-woken`);
        check(`after-prompt (${round}): woken to the lock screen`, k.showing && !k.bouncerShowing &&
            Main.modalCount === 1, `bouncer ${k.bouncerShowing}, modal ${Main.modalCount}`);
        let up = false, swipes = 0;
        while (!up && swipes < 3) {
            swipes++;
            await swipeUp();
            up = await until(() => padShown(k), 6000);
        }
        await shot(`after-prompt-${round}-swiped`);
        check(`after-prompt (${round}): swiped up, the PIN pad on the screen`, up,
            `${swipes} swipe(s); bouncer ${k.bouncerShowing}, modal ${Main.modalCount}`);
        if (!up)
            return;
        if (round === 'first') {
            // asleep with the PIN pad up, and awake again: the lock screen, then the same swipe
            continue;
        }
        for (const digit of ['1', '2', '3', '4'])
            await tap(named(k.actor, digit));
        await tap(named(k.actor, 'enter'));
        check('after-prompt: 1234 unlocks', await until(() => !k.showing, 30000));
    }
}

// the pattern grid on the screen: every cell drawn, the bouncer's state saying so
const gridShown = k => k.bouncerShowing && k._bouncer?.kind === 'pattern' && k._bouncer.onScreen;

// asleep by the timeout and awake by the power key, as the phone does
async function sleepWake(power, between = null) {
    power.goToSleep('timeout');
    await sleep(2500);
    await between?.();
    power.wakeUp('power');
    await sleep(1500);
}

async function swipeTo(k, shown) {
    let up = false, swipes = 0;
    while (!up && swipes < 3) {
        swipes++;
        await swipeUp();
        up = await until(() => shown(k), 6000);
    }
    return up;
}

// a finger over the pattern's cells (1-9 as on a keypad), in order
async function drawPattern(k, dots) {
    const centre = i => {
        const cell = k._bouncer._cells[i - 1].cell;
        const [x, y] = cell.get_transformed_position();
        const [w, h] = cell.get_transformed_size();
        return [x + w / 2, y + h / 2];
    };
    const points = [...dots].map(d => centre(Number(d)));
    touchscreen().notify_touch_down(now(), 0, ...points[0]);
    for (let i = 1; i < points.length; i++) {
        for (let j = 1; j <= 6; j++) {
            await sleep(16);
            const [ax, ay] = points[i - 1], [bx, by] = points[i];
            touchscreen().notify_touch_motion(now(), 0, ax + (bx - ax) * j / 6, ay + (by - ay) * j / 6);
        }
    }
    await sleep(30);
    touchscreen().notify_touch_up(now(), 0);
}

async function recovery() {
    const k = keyguard(), power = ext()._power;
    const shell = new Gio.Settings({schema_id: 'vibeos.Shell'});

    // 1: the bouncer destroyed under the keyguard: the swipe up makes it again, never a bouncer that is not there
    await sleepWake(power);
    k._bouncer?.destroy();
    check('recovery 1: a bouncer destroyed under it is gone', k._bouncer === null);
    check('recovery 1: swiped up, the PIN pad made again and on the screen', await swipeTo(k, padShown),
        `bouncer ${k.bouncerShowing}`);
    await shot('recovery-1');

    // 2: the S20's state, made by hand: said to be showing, none up, the lock screen faded, a finger left down. The
    // wake makes the lock screen from scratch, and the swipe up works
    power.goToSleep('timeout');
    await sleep(2500);
    k._dropBouncer();
    k._bouncerActive = false;
    k.bouncerShowing = true;
    k._f = 0;
    k._content.opacity = 0;
    k._down = {seq: 7, x: 540, y: 2000, t: 0, f: 0};
    k._tracking = true;
    power.wakeUp('power');
    await sleep(1500);
    check('recovery 2: woken, the lock screen made from scratch', !k.bouncerShowing && k._f === 1 && !k._down &&
        !k._tracking && k._content.opacity === 255, `bouncer ${k.bouncerShowing} f ${k._f} down ${!!k._down}`);
    check('recovery 2: swiped up, the PIN pad on the screen', await swipeTo(k, padShown));

    // 3: a bouncer whose keys never come on the screen (its appear stuck at nothing): made again a second after
    await sleepWake(power);
    const stuck = k._bouncer;
    stuck.appear = function () {
        this._rows.forEach(row => row.forEach(actor => (actor.opacity = 0)));
    };
    await swipeUp();
    const remade = await until(() => k._bouncer && k._bouncer !== stuck && padShown(k), 6000);
    check('recovery 3: keys never drawn: the bouncer made again, on the screen', remade,
        `same ${k._bouncer === stuck}, bouncer ${k.bouncerShowing}`);
    await shot('recovery-3');

    // 4: the lock type changed while locked, then while asleep: the bouncer there kept until the wake, made then
    await sleepWake(power);
    const before = k._bouncer;
    shell.set_string('lock-type', 'pattern');
    await sleep(500);
    check('recovery 4: changed while locked: the PIN pad kept for now', k._bouncer === before && before.kind === 'pin');
    await sleepWake(power, async () => {
        check('recovery 4: asleep: still the PIN pad, nothing made under the dark screen', k._bouncer === before);
    });
    check('recovery 4: woken: the pattern made', k._bouncer !== before && k._bouncer?.kind === 'pattern');
    check('recovery 4: swiped up, the pattern on the screen', await swipeTo(k, gridShown));
    await shot('recovery-4-pattern');
    power.goToSleep('timeout');
    await sleep(2500);
    shell.set_string('lock-type', 'pin');
    const asleep = k._bouncer;
    await sleep(500);
    check('recovery 4: changed while asleep: nothing made under the dark screen', k._bouncer === asleep);
    shell.set_string('lock-type', 'pattern');
    power.wakeUp('power');
    await sleep(1500);
    check('recovery 4: changed back while asleep, woken: a pattern again', k._bouncer?.kind === 'pattern');
    check('recovery 4: swiped up, the pattern on the screen again', await swipeTo(k, gridShown));
    await drawPattern(k, '1234');
    check('recovery 4: the pattern 1-2-3-4 unlocks', await until(() => !k.showing, 30000));
    shell.set_string('lock-type', 'pin');
}

// ---- tv: a TV beside the phone (the second virtual monitor)
const PHONE = 'Meta-0', TV = 'Meta-1';

function displayCall(method, params) {
    return new Promise((resolve, reject) => Gio.DBus.session.call('org.gnome.Mutter.DisplayConfig',
        '/org/gnome/Mutter/DisplayConfig', 'org.gnome.Mutter.DisplayConfig', method, params, null,
        Gio.DBusCallFlags.NONE, 10000 * SLOW, null, (bus, res) => {
            try {
                resolve(bus.call_finish(res));
            } catch (e) {
                reject(e);
            }
        }));
}

// mutter's state: the modes of a connector (current, preferred), the logical monitor it is in
async function displays() {
    const [serial, monitors, logical, props] = (await displayCall('GetCurrentState', null)).recursiveUnpack();
    const modes = c => monitors.find(([spec]) => spec[0] === c)?.[1] ?? [];
    return {
        serial,
        physical: props['layout-mode'] === 2,
        current: c => modes(c).find(m => m[6]['is-current']) ?? null,
        preferred: c => modes(c).find(m => m[6]['is-preferred']) ?? modes(c)[0] ?? null,
        of: c => logical.find(l => l[5].some(spec => spec[0] === c)) ?? null,
    };
}

// the screens: the phone's alone (the TV unplugged), or the TV on to its right at @scale (plugged in), for now
async function setTv(on, scale = 1) {
    const d = await displays();
    const phone = d.of(PHONE), phoneMode = d.current(PHONE);
    const config = [[0, 0, phone[2], phone[3], true, [[PHONE, phoneMode[0], {}]]]];
    if (on) {
        const width = phoneMode[phone[3] % 2 ? 2 : 1];
        config.push([d.physical ? width : Math.round(width / phone[2]), 0, scale, 0, false,
            [[TV, (d.current(TV) ?? d.preferred(TV))[0], {}]]]);
    }
    say('INFO', `${at()}: the TV ${on ? `plugged in, at ${scale}` : 'unplugged'}`);
    await displayCall('ApplyMonitorsConfig',
        new GLib.Variant('(uua(iiduba(ssa{sv}))a{sv})', [d.serial, 1, config, {}]));
}

const tvMonitor = () => global.backend.get_monitor_manager().get_monitors().find(m => m.get_connector() === TV) ?? null;
const tvOn = () => !!tvMonitor()?.is_active() && Main.layoutManager.monitors.length === 2;
const tvOff = () => !!tvMonitor() && !tvMonitor().is_active() && Main.layoutManager.monitors.length === 1;
const monitorsText = () => Main.layoutManager.monitors.map(m => `${m.x},${m.y} ${m.width}x${m.height}`).join(' | ');
const tvLauncherShown = external => !!external._window?.get_compositor_private()?.visible &&
    external._window.get_monitor() === external._tv?.index;

// the first frame painted of each window of the TV's launcher: where its buffer was, and the TV's monitor then
const tvFirstFrames = [];
function watchTvFrames(external) {
    global.display.connect('window-created', (display, win) => {
        if (!external._client?.owns_window(win))
            return;
        win.get_compositor_private()?.connect('first-frame', () => {
            const m = external._tv ? Main.layoutManager.monitors[external._tv.index] : null;
            const b = win.get_buffer_rect();
            tvFirstFrames.push({buffer: [b.x, b.y, b.width, b.height], tv: m ? [m.x, m.y, m.width, m.height] : null,
                fullscreen: win.is_fullscreen()});
        });
    });
}

// the launcher started after @n first frames: its first frame already over the whole TV, no window-sized frame and
// no gap (a panel's height) before it is made fullscreen
async function checkTvFirstFrame(what, n) {
    await until(() => tvFirstFrames.length > n, 30000);
    const f = tvFirstFrames[n];
    check(`${what}: the first frame of its launcher over the whole TV`,
        !!f?.tv && f.buffer.every((v, i) => v === f.tv[i]),
        f ? `${f.buffer.join(',')}${f.fullscreen ? ' fullscreen' : ''}; the TV ${f.tv?.join(',')}` : 'none');
}

async function unlockPin(k, what) {
    const up = await swipeTo(k, padShown);
    check(`${what}: swiped up, the PIN pad`, up, `bouncer ${k.bouncerShowing}`);
    if (!up)
        return false;
    for (const digit of ['1', '2', '3', '4'])
        await tap(named(k.actor, digit));
    await tap(named(k.actor, 'enter'));
    const unlocked = await until(() => !k.showing, 30000);
    check(`${what}: 1234 unlocks`, unlocked);
    await sleep(1000);
    return unlocked;
}

// the session started locked with the TV plugged in: the TV turned off, nothing of the phone's on it
async function tvAtStart() {
    const hold = ext()?._hold, external = ext()?._external;
    check('tv: the displays\' hold and the TV\'s launcher there', !!hold && !!external);
    if (!hold || !external)
        return;
    const off = await until(() => tvOff() && hold._held.has(TV), 60000);
    check('tv: plugged in while locked (at the start): turned off until the unlock', off,
        `${monitorsText()}; the TV ${tvMonitor()?.is_active() ? 'on' : 'off'}`);
    check('tv: no launcher for it meanwhile', !external._tv && !external._client);
    watchTvFrames(external);
    await shot('tv-0-held-at-start');
}

async function tvRule() {
    const k = keyguard(), power = ext()._power, hold = ext()._hold, external = ext()._external;
    if (!hold || !external)
        return;
    const phone = () => Main.layoutManager.primaryMonitor;
    const phoneWindow = () => ext()._home?.window?.get_compositor_private() ?? null;

    // unlocked: the TV on again as it came on, its launcher started
    check('tv: unlocked: the TV on again', await until(tvOn, 30000), monitorsText());
    check('tv: unlocked: its launcher started at once', await until(() => !!external._tv && !!external._client, 10000));
    const shown = await until(() => tvLauncherShown(external), 150000);
    say('INFO', `the TV's launcher ${shown ? '' : 'not '}shown, ${at()}`);
    await checkTvFirstFrame('tv: unlocked', 0);
    await shot('tv-0-unlocked');

    // 1: unplugged and plugged in again while unlocked: on, its launcher at once
    await setTv(false);
    check('tv 1: unplugged: off, its launcher stopped', await until(() => tvOff() && !external._client, 20000),
        monitorsText());
    let frames = tvFirstFrames.length;
    await setTv(true);
    await sleep(3000);
    check('tv 1: plugged in while unlocked: on, not held', tvOn() && !hold._held.size, monitorsText());
    check('tv 1: its launcher started at once', await until(() => !!external._tv && !!external._client, 10000));
    check('tv 1: its launcher on the TV', await until(() => tvLauncherShown(external), 150000));
    await checkTvFirstFrame('tv 1', frames);
    await shot('tv-1-plugged-in-unlocked');

    // 2: locked by the power key with the TV on: the phone's panel alone
    power.goToSleep('power');
    await sleep(2500);
    const p = phone(), layer = power.layer;
    check('tv 2: locked: the TV still on', tvOn(), monitorsText());
    check('tv 2: the lock the phone\'s alone, no grab: the TV\'s mouse and keyboard work on',
        k.showing && k._besideTv && !k._grab && !power._grab && !global.stage.get_grab_actor(),
        `beside ${k._besideTv}, grab ${global.stage.get_grab_actor()}`);
    check('tv 2: black over the phone\'s panel alone', layer.visible && layer.x === p.x && layer.y === p.y &&
        layer.width === p.width && layer.height === p.height, `${layer.x},${layer.y} ${layer.width}x${layer.height}`);
    check('tv 2: the outputs on, the screen saver not active (no suspend)', !power._outputsAreOff && !power._active);
    check('tv 2: the TV\'s launcher still shown', tvLauncherShown(external));
    if (phoneWindow())
        check('tv 2: the phone\'s launcher hidden', !phoneWindow().visible);
    await shot('tv-2-locked-beside');

    // 3: the power key: the phone wakes to its lock screen, the TV as it was; 1234 unlocks there
    power.wakeUp('power');
    await sleep(1500);
    check('tv 3: the power key: the lock screen on the phone\'s screen', lockShowing() && k.actor.x === p.x &&
        k.actor.width === p.width, `${k.actor.x} ${k.actor.width}`);
    check('tv 3: the TV still on, its launcher shown', tvOn() && tvLauncherShown(external));
    await shot('tv-3-woken-beside');
    if (await unlockPin(k, 'tv 3')) {
        check('tv 3: unlocked: the TV and its launcher untouched', tvOn() && tvLauncherShown(external));
        if (phoneWindow())
            check('tv 3: the phone\'s launcher back', phoneWindow().visible);
    }

    // 4: unplugged while locked: a whole lock; plugged in again at another scale: off until the unlock
    power.goToSleep('power');
    await sleep(2500);
    power.wakeUp('power');
    await sleep(1500);
    await setTv(false);
    check('tv 4: unplugged while locked: off, a whole lock again',
        await until(() => tvOff() && !k._besideTv && !!k._grab, 20000), `beside ${k._besideTv}`);
    const d = await displays();
    const mode = d.current(TV) ?? d.preferred(TV);
    const scale = mode[5].find(x => Math.abs(x - 2) < 0.01) ?? mode[5].find(x => Math.abs(x - 1) > 0.01) ?? 1;
    await setTv(true, scale);
    check('tv 4: plugged in again while locked: off until the unlock',
        await until(() => tvOff() && hold._held.has(TV), 30000), monitorsText());
    check('tv 4: no launcher for it meanwhile', !external._tv && !external._client);
    check('tv 4: a whole lock still', k.showing && !k._besideTv && !!k._grab);
    await shot('tv-4-plugged-in-locked');

    // 5: unlocked: on again at the mode and scale it came on with, its launcher back
    frames = tvFirstFrames.length;
    if (await unlockPin(k, 'tv 5')) {
        const on = await until(tvOn, 30000);
        const after = await displays();
        check('tv 5: unlocked: the TV on again at the scale it came on with', on &&
            Math.abs((after.of(TV)?.[2] ?? 0) - scale) < 0.01, `scale ${after.of(TV)?.[2]}, ${scale} wanted`);
        check('tv 5: ... and its mode', after.current(TV)?.[0] === mode[0], `${after.current(TV)?.[0]}`);
        check('tv 5: its launcher back', await until(() => !!external._client, 10000) &&
            await until(() => tvLauncherShown(external), 150000));
        await checkTvFirstFrame('tv 5 (at its scale)', frames);
        await shot('tv-5-unlocked-again');
    }
}

export async function run() {
    started = true;
    say('INFO', `case ${CASE}; startup complete at ${at()}`);
    const state = () => extension()?.state;
    if (CASE === 'broken') {
        await broken;
        return;
    }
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
    } else if (['normal', 'slow', 'after-prompt', 'recovery', 'tv'].includes(CASE)) {
        const locked = await until(() => lockShowing() && !cover() && !!frames.lockFirst, 300000);
        check('the lock screen up and on the screen, the cover gone', locked, `from ${frames.lockFirst}`);
        if (CASE === 'slow' && Main.layoutManager._lockedStartup) {
            check('slow: the stage held hidden until the lock screen (lockedStartup)',
                frames.first?.startsWith('lock screen'), frames.first);
        } else if (CASE === 'slow') {
            check('slow: the first frame the cover alone or the lock screen',
                /^(cover|lock screen)/.test(frames.first ?? ''), frames.first);
        } else
            check('normal: the first frame the lock screen', frames.first?.startsWith('lock screen'), frames.first);
        await shot('lock-screen');
        if (locked && CASE === 'tv')
            await tvAtStart();
        if (locked)
            await unlockWithPin();
        else
            checkFrames('all along');
        if (locked && CASE === 'after-prompt')
            await afterPrompt();
        if (locked && CASE === 'recovery')
            await recovery();
        if (locked && CASE === 'tv')
            await tvRule();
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
        // a shell without lockedStartup can complete its startup before its first frame is painted: the frames are
        // judged once there is one (an emulated shell's first paint can take a minute)
        await until(() => frames.all > 0, 120000);
        checkFrames('all along');
        check('the start counted: 1 in a row', / 1$/.test(failureCount()), failureCount());
        if (CASE === 'throw-enable')
            check('enable() threw: the extension in ERROR', state() === ExtensionState.ERROR, `state ${state()}`);
        await shot('restarting');
    }
    say(failures ? `${failures} FAILED` : 'ALL PASSED');
}
