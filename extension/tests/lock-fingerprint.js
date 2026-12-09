// lock-fingerprint.js (lock-fingerprint.sh's automation script): fingerprint unlock in the whole extension, against the
// real fprintd on libfprint's virtual device. A print is enrolled for right-index-finger through fprintd (a connection
// of the script's own); a finger on the sensor is the device's socket told SCAN print-a (the enrolled one) or
// SCAN print-b (another). Whether fprintd holds the device is asked from that connection too: a Claim of its own fails
// with AlreadyInUse while the shell holds it.
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

import {ext, keyguard, say, shot} from './lock-fail-closed-frames.js';

const FP = 'net.reactivated.Fprint';
const IDEVICE = 'net.reactivated.Fprint.Device';
const SOCKET = GLib.getenv('FP_SOCKET');
let failures = 0;
let started = false;

function check(name, ok, detail = '') {
    say(ok ? 'PASS' : 'FAIL', name, detail);
    if (!ok)
        failures++;
}
const sleep = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));
async function until(cond, ms) {
    const end = Date.now() + ms;
    while (Date.now() < end) {
        if (cond())
            return true;
        await sleep(100);
    }
    return cond();
}

// ---- fprintd, from a connection of the script's own

const bus = Gio.DBusConnection.new_for_address_sync(GLib.getenv('DBUS_SYSTEM_BUS_ADDRESS'),
    Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION, null, null);
let device = null;
function call(method, params = null, path = device, iface = IDEVICE) {
    return new Promise((resolve, reject) => bus.call(FP, path, iface, method, params, null, Gio.DBusCallFlags.NONE,
        30000, null, (c, res) => {
            try {
                resolve(c.call_finish(res).deep_unpack());
            } catch (e) {
                reject(e);
            }
        }));
}
// the virtual device's socket: one command a connection, its answer read to the end
async function command(text) {
    const client = new Gio.SocketClient();
    const conn = await new Promise((resolve, reject) => client.connect_async(
        new Gio.UnixSocketAddress({path: SOCKET}), null, (c, res) => {
            try {
                resolve(c.connect_finish(res));
            } catch (e) {
                reject(e);
            }
        }));
    conn.get_output_stream().write_bytes(new GLib.Bytes(new TextEncoder().encode(text)), null);
    const input = conn.get_input_stream();
    while (input.read_bytes(1024, null).get_size() > 0)
        ;
    conn.close(null);
}
// fprintd holds the device for someone (the shell): a Claim of this connection's is refused
async function heldByShell() {
    try {
        await call('Claim', new GLib.Variant('(s)', ['']));
    } catch (e) {
        return Gio.DBusError.get_remote_error(e) === 'net.reactivated.Fprint.Error.AlreadyInUse';
    }
    await call('Release');
    return false;
}
// a print for right-index-finger: Claim, EnrollStart, SCAN print-a for fprintd's duplicate check and each stage
async function enrol() {
    const statuses = [];
    const id = bus.signal_subscribe(FP, IDEVICE, 'EnrollStatus', device, null, Gio.DBusSignalFlags.NONE,
        (_c, _s, _p, _i, _n, params) => statuses.push(params.deep_unpack()));
    await call('Claim', new GLib.Variant('(s)', ['']));
    await call('EnrollStart', new GLib.Variant('(s)', ['right-index-finger']));
    for (let i = 0; i < 20 && !statuses.some(([, done]) => done); i++) {
        await command('SCAN print-a');
        await sleep(200);
    }
    await call('EnrollStop');
    await call('Release');
    bus.signal_unsubscribe(id);
    return statuses.map(([s]) => s);
}

// ---- the shell

const fingerprint = () => ext()?._fingerprint ?? null;
const power = () => ext()?._power ?? null;
let touch = null;
function touchscreen() {
    touch ??= global.stage.context.get_backend().get_default_seat()
        .create_virtual_device(Clutter.InputDeviceType.TOUCHSCREEN_DEVICE);
    return touch;
}
function* actors(root) {
    for (const child of root.get_children()) {
        yield child;
        yield* actors(child);
    }
}
const named = (root, name) => [...actors(root)].find(a => a.name === name && a.mapped);
const now = () => GLib.get_monotonic_time();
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
    const x = m.x + m.width / 2, y0 = m.y + m.height * 0.85, y1 = m.y + m.height * 0.3;
    touchscreen().notify_touch_down(now(), 0, x, y0);
    for (let i = 1; i <= 8; i++) {
        await sleep(16);
        touchscreen().notify_touch_motion(now(), 0, x, y0 + (y1 - y0) * i / 8);
    }
    touchscreen().notify_touch_up(now(), 0);
}
async function bouncerUp(k) {
    for (let i = 0; i < 3 && !k.bouncerShowing; i++) {
        await swipeUp();
        await until(() => k.bouncerShowing, 6000);
    }
    return k.bouncerShowing;
}
async function enterPin(k) {
    for (const key of ['1', '2', '3', '4', 'enter'])
        await tap(named(k.actor, key));
    return until(() => !k.showing, 20000);
}
// asleep and awake again by the power key
async function sleepWake(between = null) {
    power().goToSleep('power');
    await sleep(2500);
    await between?.();
    power().wakeUp('power');
    await sleep(2500);
}
// the senders of the Claims the bus monitor saw so far, in order
function claimants() {
    const [, bytes] = GLib.file_get_contents(GLib.getenv('CLAIMS_LOG'));
    return [...new TextDecoder().decode(bytes).matchAll(/^method call .* sender=(\S+) .*member=Claim$/gm)]
        .map(m => m[1]);
}
// the bouncer's two messages, the second's lines joined
const messages = k => {
    const m = k._bouncer?._messages;
    return m ? [m._primary.actor._text, m._secondary.map(l => l.actor._text).filter(t => t).join(' ')] : [];
};

async function lockRules() {
    const k = keyguard(), fp = fingerprint();
    check('the extension made the fingerprint unlock', !!fp && k.fingerprint === fp);
    const [path] = await call('GetDefaultDevice', null, '/net/reactivated/Fprint/Manager',
        'net.reactivated.Fprint.Manager');
    device = path;
    const stages = bus.call_sync(FP, device, 'org.freedesktop.DBus.Properties', 'Get',
        new GLib.Variant('(ss)', [IDEVICE, 'num-enroll-stages']), null, Gio.DBusCallFlags.NONE, -1, null)
        .deep_unpack()[0].deep_unpack();
    const statuses = await enrol();
    check('a print enrolled through fprintd', statuses.at(-1) === 'enroll-completed',
        `${stages} stages: ${statuses.join(' ')}`);

    // the session starts locked: the first unlock after the start needs the PIN
    await sleepWake();
    check('boot: the lock screen up, the screen on, a print set up: the device not held', k.showing &&
        !(await heldByShell()) && !fp.held && fp.reason === 'restart', `${fp.reason}`);
    check('boot: the bouncer asks for the PIN after the restart', await bouncerUp(k) &&
        messages(k)[0] === 'Enter PIN' && messages(k)[1] === 'PIN is required after device restarts',
        JSON.stringify(messages(k)));
    await sleep(800); // the bouncer settled in the picture
    await shot('1-boot-bouncer');
    check('boot: the PIN unlocks', await enterPin(k));
    check('boot: nothing held unlocked', !(await heldByShell()));

    // lock with the screen off: nothing held until the screen is on
    power().goToSleep('power');
    await sleep(2500);
    check('held: not while the screen is off', k.showing && !(await heldByShell()));
    power().wakeUp('power');
    check('held: held once the screen is on', await until(() => fp.held && fp._verifying, 5000) &&
        await heldByShell());
    await shot('2-lock-screen-armed');
    check('bouncer: "Unlock with PIN or fingerprint"', await bouncerUp(k) &&
        messages(k)[0] === 'Unlock with PIN or fingerprint', JSON.stringify(messages(k)));
    await sleep(800);
    await shot('3-bouncer-pin-or-fingerprint');
    // another finger on the bouncer
    await command('SCAN print-b');
    check('bouncer: a finger not recognized is said', await until(() =>
        messages(k)[0] === 'Fingerprint not recognized', 5000) && messages(k)[1] === 'Try again or enter PIN',
    JSON.stringify(messages(k)));
    await shot('4-bouncer-not-recognized');
    k.back();
    await sleep(1500);

    // the screen off and on 5 times: fprintd's cancels, none counted
    for (let i = 0; i < 5; i++)
        await sleepWake();
    check('cancel: 5 screen off and on, the cancels\' verify-no-match not counted', fp.failures === 1 &&
        fp.held && fp._verifying, `${fp.failures}`);
    // released in the AOD (the shell's dozing state, as the power key gives it with the AOD on) and back
    power().goToSleep('power');
    await sleep(2500);
    check('held: let go with the screen off', !(await heldByShell()) && !fp.held);
    power().wakeUp('power');
    await until(() => fp.held && fp._verifying, 5000);

    // not recognized on the lock screen: said there, and nothing moves (Android shakes nothing for a fingerprint)
    await command('SCAN print-b');
    check('lock screen: "Fingerprint not recognized" where the charging line is', await until(() =>
        k._fingerprintText === 'Fingerprint not recognized', 5000) && fp.failures === 2, `${fp.failures}`);
    await sleep(150);
    check('lock screen: the lock icon stays where it is', k._lockIcon.translation_x === 0 &&
        k._lockIcon.get_transition('translation-x') === null, `${k._lockIcon.translation_x}`);
    await shot('5-lock-screen-not-recognized');
    // 3 more: the 5th locks fingerprint out, the bouncer comes up and says why
    for (let i = 0; i < 3; i++) {
        await until(() => fp._verifying, 5000);
        await command('SCAN print-b');
        await until(() => fp.failures === 3 + i, 5000);
    }
    check('lockout: 5 not recognized, the device let go', await until(() => !fp.held, 5000) &&
        fp.failures === 5 && !(await heldByShell()), `${fp.failures}`);
    check('lockout: the bouncer comes up: "PIN is required after too many attempts"', await until(() =>
        k.bouncerShowing, 5000) && await until(() => messages(k)[1] === 'PIN is required after too many attempts',
        5000) && messages(k)[0] === 'Enter PIN', JSON.stringify(messages(k)));
    await shot('6-lockout-bouncer');
    // 30 s on (the module's clock moved on rather than waited for)
    const real = fp._now;
    fp._now = () => real() + 31;
    fp.lockoutEnded();
    check('lockout: over after 30 s, held again', await until(() => fp.held && fp._verifying, 5000));
    check('lockout: over, the bouncer says "Unlock with PIN or fingerprint" again', await until(() =>
        messages(k)[0] === 'Unlock with PIN or fingerprint', 2000), JSON.stringify(messages(k)));
    k.back();
    await sleep(1500);

    // a match unlocks, and the device goes with the lock screen
    await command('SCAN print-a');
    check('match: unlocked by the fingerprint', await until(() => !k.showing, 10000));
    check('match: the count starts again, the device let go', fp.failures === 0 && !fp.held &&
        !(await heldByShell()));
    await shot('7-unlocked-by-fingerprint');
    // unlocked, the screen on: nobody claims the device (GNOME's own fingerprint login and unlock would)
    const claimsUnlocked = claimants().length;
    await sleep(4000);
    check('claims: none while unlocked', !k.showing && claimants().length === claimsUnlocked,
        `${claimants().length - claimsUnlocked}`);

    // 72 h after the PIN: the PIN again, and the bouncer says why
    fp._now = () => real() + 31 + 72 * 3600;
    await sleepWake();
    check('72h: not held 72 h after the PIN', k.showing && !fp.held && fp.reason === 'timeout' &&
        !(await heldByShell()), `${fp.reason}`);
    check('72h: the bouncer: "Added security required. PIN not used for a while."', await bouncerUp(k) &&
        messages(k)[0] === 'Enter PIN' && messages(k)[1] === 'Added security required. PIN not used for a while.',
    JSON.stringify(messages(k)));
    await sleep(800); // the bouncer settled in the picture
    await shot('8-72h-bouncer');
    check('72h: the PIN unlocks, and fingerprint is back at the next lock', await enterPin(k));
    await sleepWake();
    check('72h: held again after the PIN', await until(() => fp.held && fp._verifying, 5000));
    fp._now = real;

    // GNOME's own ways into its lock screen, each the keyguard's: no UnlockDialog of GNOME's is ever made, so its GDM
    // fingerprint conversation (pam_fprintd, gdm-fingerprint) never starts. Without logind (this test's shell) GNOME
    // Shell makes no screen shield at all; lock-route.sh checks power.js's hold of one.
    const shield = Main.screenShield;
    if (shield) {
        shield.lock(false);
        shield.activate(false);
        shield.showDialog();
        await sleep(1500);
        check('claims: GNOME\'s own unlock dialog never made', !shield._dialog && k.showing);
    } else {
        say('INFO', 'no screen shield in this shell (no logind): GNOME\'s unlock dialog cannot be made here');
    }
    // every Claim the bus saw: the lock screen's (this shell's connection) or this script's probes
    const mine = [Gio.DBus.system.get_unique_name(), bus.get_unique_name()];
    const all = claimants();
    const shells = all.filter(c => c === mine[0]).length;
    check('claims: every Claim the lock screen\'s or the probes\', nobody else\'s', all.length > 0 &&
        all.every(c => mine.includes(c)) && shells > 0, `${all.length} claims, ${shells} the shell's: ` +
        `${[...new Set(all)].join(' ')} (the shell ${mine[0]}, the script ${mine[1]})`);
}

// a short press of the power key, as the key gives it
async function powerPress() {
    power()._powerKey(true, 0);
    await sleep(120);
    power()._powerKey(false, 0);
    await sleep(400);
}

// Android's side sensor toast (sidefps.js): while an app sets a fingerprint up with its window in front (vibeos.Shell
// FingerprintEnrolling, from a session bus connection of the script's own), a short press of the power key leaves the
// screen on and shows "To end setup, turn off screen" with Turn off for 3 s; Turn off turns the screen off; with
// another app in front, after enrolling = false, and after the caller left the bus, the press turns the screen off again
async function sideFps() {
    const k = keyguard(), toast = ext()._sideFps, service = ext()._service;
    const unlock = async () => {
        await until(() => k.showing && fingerprint().held && fingerprint()._verifying, 8000);
        await command('SCAN print-a');
        return until(() => !k.showing, 10000);
    };
    check('side sensor: unlocked for it', await unlock());
    await sleep(1000);
    const address = Gio.dbus_address_get_for_bus_sync(Gio.BusType.SESSION, null);
    const caller = () => Gio.DBusConnection.new_for_address_sync(address,
        Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION, null, null);
    // (asynchronous: the service is this very process, which answers from its main loop)
    const enrolling = (conn, on) => new Promise((resolve, reject) => conn.call('vibeos.Shell', '/vibeos/Shell',
        'vibeos.Shell', 'FingerprintEnrolling', new GLib.Variant('(sb)', ['test.Enroller', on]), null,
        Gio.DBusCallFlags.NONE, 5000, null, (c, res) => {
            try {
                c.call_finish(res);
                resolve();
            } catch (e) {
                reject(e);
            }
        }));
    const front = service._focusAppId;
    service._focusAppId = () => 'test.Enroller';
    let conn = caller();
    await enrolling(conn, true);
    check('side sensor: the app sets a fingerprint up', service.fingerprintEnrolling);
    await powerPress();
    check('side sensor: a press leaves the screen on and shows the toast', power().interactive && toast.showing &&
        toast._text.text === 'To end setup, turn off screen' && toast._label.text === 'Turn off');
    const m = Main.layoutManager.primaryMonitor;
    const [, y] = toast.actor.get_transformed_position();
    check('side sensor: at the bottom of the screen', y + toast.actor.height <= m.y + m.height &&
        y > m.y + m.height * 0.8, `${y} ${toast.actor.height}`);
    await shot('9-side-sensor-toast');
    await sleep(3200);
    check('side sensor: gone after 3 s, the screen still on', !toast.showing && power().interactive);
    await sleep(500);
    await powerPress();
    await sleep(2000);
    await powerPress();
    await sleep(1600);
    check('side sensor: another press keeps it 3 s more', toast.showing && power().interactive);
    await tap(toast._button);
    check('side sensor: Turn off turns the screen off, the toast goes', await until(() => !power().interactive,
        3000) && !toast.showing);
    await sleep(1500);
    power().wakeUp('power');
    await sleep(1500);
    check('side sensor: unlocked again', await unlock());
    await sleep(1000);
    // another app in front: the key as ever
    service._focusAppId = () => 'test.Other';
    await powerPress();
    check('side sensor: another app in front: the press turns the screen off', await until(() =>
        !power().interactive, 3000) && !toast.showing);
    await sleep(1500);
    power().wakeUp('power');
    await sleep(1500);
    check('side sensor: unlocked again', await unlock());
    await sleep(1000);
    service._focusAppId = () => 'test.Enroller';
    await enrolling(conn, false);
    check('side sensor: enrolling = false ends it', !service.fingerprintEnrolling);
    await powerPress();
    check('side sensor: after enrolling = false the press turns the screen off', await until(() =>
        !power().interactive, 3000));
    await sleep(1500);
    power().wakeUp('power');
    await sleep(1500);
    check('side sensor: unlocked again', await unlock());
    await sleep(1000);
    await enrolling(conn, true);
    await powerPress();
    check('side sensor: set up again: the toast', toast.showing && power().interactive);
    conn.close_sync(null);
    conn = null;
    check('side sensor: the caller gone from the bus: it ends, the toast goes', await until(() =>
        !service.fingerprintEnrolling && !toast.showing, 5000));
    await sleep(500);
    await powerPress();
    check('side sensor: after the caller went the press turns the screen off', await until(() =>
        !power().interactive, 3000));
    service._focusAppId = front;
}

export function init() {
    GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, 600, () => {
        if (!started) {
            say('FAIL', 'the startup never completed');
            say('1 FAILED');
            Meta.exit(Meta.ExitCode.ERROR);
        }
        return GLib.SOURCE_REMOVE;
    });
    if (!Main.layoutManager._startingUp) {
        GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
            run().catch(logError).finally(() => Meta.exit(Meta.ExitCode.SUCCESS));
            return GLib.SOURCE_REMOVE;
        });
    }
}

export async function run() {
    if (started)
        return;
    started = true;
    try {
        // the extension on now: it starts locked
        new Gio.Settings({schema_id: 'org.gnome.shell'}).set_strv('enabled-extensions', ['shell@vibeos']);
        check('the lock screen up once the extension is on', await until(() => keyguard()?.showing, 120000));
        await sleep(3000);
        // a PIN set, as Settings sets it (secret.js reads lock-type; the stand-in vibeos-auth knows 1234)
        const secret = ext()._secret;
        secret._settings.set_string('lock-type', 'pin');
        secret.refresh?.();
        await sleep(500);
        await lockRules();
        await sideFps();
    } catch (e) {
        logError(e);
        failures++;
    }
    say(failures ? `${failures} FAILED` : 'ALL PASSED');
}
