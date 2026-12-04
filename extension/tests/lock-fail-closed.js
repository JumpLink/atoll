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
//   broken        the extension does not load, so it puts up no cover: with the vibeos session mode's lockedStartup
//                 (patches/gnome-shell/0006), the shell never shows its stage, nothing is painted, and the session is
//                 asked to end; the startup never completes, so these checks run from init()
// With lockedStartup the late start (slow) shows no stage before its lock screen, the stage held hidden until then;
// without it the stage is shown after the 15 s hold, with the cover alone on it if the lock screen comes later than
// that, or the lock screen first if sooner (as in an emulated shell whose hold is stretched).
// The frames are recorded by lock-fail-closed-frames.js, which the extension's copy loads first. Pictures go to shots/
// (LOCK_SHOTS in lock-fail-closed.sh keeps them).
import Clutter from 'gi://Clutter';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';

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
    } else if (CASE === 'normal' || CASE === 'slow') {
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
