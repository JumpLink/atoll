// The lock screen's polkit agent takes polkit's object path over from GNOME Shell's own (authprompt.js), in a headless
// GNOME Shell of the test's own whose vibeos session mode starts the whole extension (admin-agent.sh runs this as the
// shell's automation script, with a stand-in polkitd on the test's system bus; admin-agent-hooks.js, in its copy of
// the extension, sets the order the extension starts in and traces the agents). By AGENT_CASE:
//   in-order     the shell's record of its components on (Main.componentManager._enabledComponents) lists GNOME's
//                agent as the extension takes over
//   late-record  GNOME's agent is on as the extension takes over and the record does not list it yet. A Galaxy S10e
//                started so (0.1.7, 12-04): the lock screen's agent found the path taken, and GNOME's password dialog
//                asked for every admin prompt until the shell started again.
//   refused      as in-order, and polkitd refuses the lock screen's agent twice (as when it is starting again): the
//                agent tries again 1 s and 2 s later, and registers at its third try
// Each way, as the extension takes over GNOME's agent goes off (polkitd hears it unregister) and the lock screen's
// registers, at its first try but when refused, the only agent registered from then on. After the lock screen's PIN,
// an admin prompt (the stand-in polkitd's BeginAuthentication) is the lock screen's PIN pad, not GNOME's dialog, and
// 1234 on it authorizes (polkit's helper a stand-in). Pictures go to shots/.
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

const DIR = GLib.path_get_dirname(GLib.filename_from_uri(import.meta.url)[0]);
const CASE = GLib.getenv('AGENT_CASE') ?? 'in-order';
const SLOW = Number(GLib.getenv('VIBEOS_TEST_SLOW') ?? '1');
const UUID = 'shell@vibeos';
const POLKITD = `${DIR}/polkitd.log`;
const PIN = '1234';
const ACTION = 'org.freedesktop.packagekit.package-install-untrusted';
const MESSAGE = 'Authentication is required to install an untrusted software package';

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
const ext = () => Main.extensionManager?.lookup(UUID)?.stateObj ?? null;
const keyguard = () => ext()?._keyguard ?? null;
const prompts = () => ext()?._authPrompts ?? null;
const lockShowing = () => !!keyguard()?.showing && !!keyguard().actor.mapped && !keyguard().occludedBy;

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

// what the stand-in polkitd heard, one line each
function polkitd() {
    try {
        return new TextDecoder().decode(GLib.file_get_contents(POLKITD)[1]).trim().split('\n').filter(l => l);
    } catch {
        return [];
    }
}
// the agents registered with it now
const registered = () => polkitd().reduce((n, l) => n + (l.startsWith('register ') ? 1 : 0) -
    (l.startsWith('unregister ') ? 1 : 0), 0);

// The shell runs run() at 'startup-complete', connected only once this script is imported: a busy (emulated) shell
// can complete its startup first, and then runs nothing. run() then runs from here, and the shell exits after it
export function init() {
    if (Main.layoutManager._startingUp)
        return;
    say('INFO', 'the startup complete before this script was imported: run() from init()');
    GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
        run().catch(logError).finally(() => Meta.exit(Meta.ExitCode.SUCCESS));
        return GLib.SOURCE_REMOVE;
    });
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
async function enterPin(root) {
    for (const key of [...PIN, 'enter']) {
        const actor = named(root, key);
        if (!actor)
            return false;
        await tap(actor);
    }
    return true;
}

async function unlock() {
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
    if (!up)
        return false;
    await sleep(500);
    await enterPin(k.actor);
    const unlocked = await until(() => !k.showing, 30000);
    check(`${PIN} entered: unlocked`, unlocked);
    return unlocked;
}

function begin() {
    Gio.DBus.system.call('org.freedesktop.PolicyKit1', '/vibeos/test', 'vibeos.test.Polkitd', 'Begin',
        new GLib.Variant('(ss)', [ACTION, MESSAGE]), null, Gio.DBusCallFlags.NONE, -1, null, (bus, res) => {
            try {
                bus.call_finish(res);
            } catch (e) {
                say('INFO', `polkitd's Begin: ${e.message}`);
            }
        });
}

export async function run() {
    say('INFO', `case ${CASE}; startup complete at ${at()}`);
    const locked = await until(() => lockShowing(), 300000);
    check('the lock screen up', locked, at());
    await until(() => !!globalThis.adminAgentTest?.takeover, 30000);
    const {calls, takeover, notes} = globalThis.adminAgentTest ?? {calls: [], takeover: null, notes: []};
    notes.forEach(note => say('INFO', note));
    say('INFO', `polkitd heard: ${polkitd().join('; ')}`);
    say('INFO', `the agents: ${calls.map(c => `${c.who} ${c.what} ${c.ok ? 'ok' : `failed (${c.error})`} at ${c.at}`)
        .join('; ') || 'nothing'}`);
    say('INFO', `the takeover: ${JSON.stringify(takeover)}`);
    if (CASE === 'late-record') {
        check('late-record: GNOME\'s agent registered and the record without it, as the extension took over',
            takeover?.registered === 1 && !takeover.record.includes('polkitAgent'));
    } else {
        check(`${CASE}: GNOME's agent registered and in the record, as the extension took over`,
            takeover?.registered === 1 && !!takeover?.record.includes('polkitAgent'));
    }
    const tries = () => calls.filter(c => c.who === 'the lock screen\'s' && c.what === 'register');
    if (CASE === 'refused') {
        await until(() => tries().some(c => c.ok), 30000);
        const ours = tries();
        check('refused: the lock screen\'s agent registered at its third try, after two refusals',
            ours.length === 3 && !ours[0].ok && !ours[1].ok && ours[2].ok,
            ours.map(c => `${c.ok ? 'ok' : 'failed'} at ${c.at}`).join(', '));
    } else {
        const ours = tries();
        check('the lock screen\'s agent registered at its first try', ours[0]?.ok === true,
            ours[0] ? (ours[0].error ?? ours[0].at) : 'never tried');
    }
    check('the lock screen\'s agent registered now', prompts()?._agent?._registered === true);
    // GNOME's on at the takeover: polkitd hears it unregister before the lock screen's registers
    const log = polkitd();
    const off = log.findIndex(l => l.startsWith('unregister '));
    check('GNOME\'s agent off before the lock screen\'s registered', takeover?.registered !== 1 ||
        (off >= 0 && off < log.findLastIndex(l => l.startsWith('register '))));
    check('one agent registered with polkitd, none refused but the two of refused',
        registered() === 1 && log.filter(l => l.startsWith('refused')).length === (CASE === 'refused' ? 2 : 0),
        `${registered()} registered`);
    check('GNOME\'s agent not registered again', !calls.some(c => c.who === 'GNOME\'s' && c.what === 'register'));

    if (!locked || !(await unlock())) {
        say(`${failures} FAILED`);
        return;
    }
    await sleep(1000);
    begin();
    const stock = () => prompts()?._stock ?? null;
    const asked = await until(() => !!prompts()?.showing || !!stock()?._currentDialog, 30000);
    await sleep(1500);
    await shot('admin-prompt');
    check('an admin prompt shown', asked);
    check('the admin prompt is the lock screen\'s PIN pad', !!prompts()?.showing && !!named(prompts().layer, '5'));
    check('GNOME\'s dialog not shown', !stock()?._currentDialog);
    if (prompts()?.showing) {
        await enterPin(prompts().layer);
        const answered = await until(() => polkitd().some(l => l.startsWith('answered')), 30000);
        check(`${PIN} on it: authorized`, answered && polkitd().includes('answered ok'),
            polkitd().filter(l => l.startsWith('answered')).join(', '));
        await sleep(1000);
        await shot('authorized');
    }
    say(failures ? `${failures} FAILED` : 'ALL PASSED');
}
