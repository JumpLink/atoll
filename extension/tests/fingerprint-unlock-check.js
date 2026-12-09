// fingerprint-unlock-check.js (run by fingerprint-unlock.sh): fingerprint.js's FingerprintUnlock on a stand-in keyguard
// and power, against a stand-in fprintd on the test's bus (its own connection, owning net.reactivated.Fprint), with a
// clock of the test's own (CLOCK_BOOTTIME seconds).
//
//   boot       the first lock after a start: fingerprints asked for (ListEnrolledFingers), the device not held,
//              the PIN needed ('restart'); after the PIN, a lock with the screen off holds nothing either
//   held       held and verifying only while the lock screen is up with the screen on, a PIN or pattern set, nothing
//              over it and not unlocking; let go at the screen off, the AOD, an app over it, the unlock, destroy
//   cancel     the verify-no-match fprintd sends for VerifyStop on an armed verify (the POCO's too) is the stop's:
//              never counted, never "not recognized", over many screen off and on; a real one before the stop is
//              counted; one crossing the stop is the stop's
//   lockout    5 not recognized: rejected with the lockout, the device let go, 'lockout'; held again 30 s later; at
//              10 and 15 the same, at 20 not until the PIN, which starts the count again; a match does too
//   match      a match unlocks (fingerprintMatched), the device let go as the unlock starts
//   help       a retry (done false) is help ("Press firmly on the sensor"), not counted
//   72h        the PIN needed 72 h after the last PIN ('timeout'), not 1 s before; lockdown ('lockdown')
//   none       no fingerprints: asked at each lock, never held; no sensor or no fprintd: asked once, never again;
//              Swipe: nothing asked
import GLib from 'gi://GLib';
import Gio from 'gi://Gio';
import System from 'system';

import {FingerprintUnlock, STRONG_AUTH_TIMEOUT_S, TIMED_LOCKOUT_S} from './fingerprint.js';

let failures = 0;
function check(name, ok, detail = '') {
    print(ok ? 'PASS' : 'FAIL', name, ok ? '' : detail);
    if (!ok)
        failures++;
}

const sleep = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));

// ---- the stand-in fprintd -------------------------------------------------------------------------------------------

const FPRINT_XML = `<node>
  <interface name="net.reactivated.Fprint.Manager">
    <method name="GetDefaultDevice"><arg type="o" direction="out"/></method>
  </interface>
  <interface name="net.reactivated.Fprint.Device">
    <method name="ListEnrolledFingers"><arg type="s" direction="in"/><arg type="as" direction="out"/></method>
    <method name="Claim"><arg type="s" direction="in"/></method>
    <method name="Release"/>
    <method name="VerifyStart"><arg type="s" direction="in"/></method>
    <method name="VerifyStop"/>
    <signal name="VerifyStatus"><arg type="s"/><arg type="b"/></signal>
  </interface>
</node>`;
const ERR = 'net.reactivated.Fprint.Error.';
const DEVICE = '/net/reactivated/Fprint/Device/0';

const fprintd = {
    fingers: ['right-index-finger'],
    present: true,
    claimedBy: null,
    verifying: false,       // VerifyStart answered, not stopped
    ended: false,           // a done status sent, VerifyStop not yet
    calls: [],
    count(method) {
        return this.calls.filter(c => c === method).length;
    },
};

const conn = Gio.DBusConnection.new_for_address_sync(GLib.getenv('DBUS_SESSION_BUS_ADDRESS'),
    Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION, null, null);
const node = Gio.DBusNodeInfo.new_for_xml(FPRINT_XML);
const status = (result, done) => conn.emit_signal(null, DEVICE, 'net.reactivated.Fprint.Device', 'VerifyStatus',
    new GLib.Variant('(sb)', [result, done]));

conn.register_object(`/net/reactivated/Fprint/Manager`, node.lookup_interface('net.reactivated.Fprint.Manager'),
    (_c, _sender, _path, _iface, method, _params, invocation) => {
        fprintd.calls.push(method);
        if (!fprintd.present)
            invocation.return_dbus_error(`${ERR}NoSuchDevice`, 'No devices available');
        else
            invocation.return_value(new GLib.Variant('(o)', [DEVICE]));
    }, null, null);

conn.register_object(DEVICE, node.lookup_interface('net.reactivated.Fprint.Device'),
    (_c, sender, _path, _iface, method, params, invocation) => {
        fprintd.calls.push(method);
        const fail = (name, text) => invocation.return_dbus_error(`${ERR}${name}`, text);
        switch (method) {
        case 'ListEnrolledFingers':
            if (!fprintd.fingers.length)
                return fail('NoEnrolledPrints', 'Failed to discover prints');
            return invocation.return_value(new GLib.Variant('(as)', [fprintd.fingers]));
        case 'Claim':
            if (fprintd.claimedBy)
                return fail('AlreadyInUse', 'Device was already claimed');
            fprintd.claimedBy = sender;
            return invocation.return_value(null);
        case 'Release':
            if (fprintd.claimedBy !== sender)
                return fail('ClaimDevice', 'Device was not claimed before use');
            if (fprintd.verifying)
                return fail('AlreadyInUse', 'Verification still in progress');
            fprintd.claimedBy = null;
            return invocation.return_value(null);
        case 'VerifyStart':
            if (fprintd.claimedBy !== sender)
                return fail('ClaimDevice', 'Device was not claimed before use');
            if (fprintd.verifying || fprintd.ended)
                return fail('AlreadyInUse', 'Verification already in progress');
            if (!fprintd.fingers.length)
                return fail('NoEnrolledPrints', 'No fingerprints enrolled');
            fprintd.verifying = true;
            return invocation.return_value(null);
        case 'VerifyStop':
            if (fprintd.claimedBy !== sender)
                return fail('ClaimDevice', 'Device was not claimed before use');
            if (fprintd.ended) {
                fprintd.ended = false;
                fprintd.verifying = false;
                return invocation.return_value(null);
            }
            if (!fprintd.verifying)
                return fail('NoActionInProgress', 'No verification in progress');
            // fprintd's cancel: the verify ends with verify-no-match, sent before the answer
            status('verify-no-match', true);
            fprintd.verifying = false;
            return invocation.return_value(null);
        }
        return fail('Internal', method);
    }, null, null);

conn.call_sync('org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus', 'RequestName',
    new GLib.Variant('(su)', ['net.reactivated.Fprint', 4]), null, Gio.DBusCallFlags.NONE, -1, null);

// a finger on the sensor while it verifies
function touch(result = 'verify-no-match', done = true) {
    if (!fprintd.verifying || fprintd.ended)
        return false;
    if (done)
        fprintd.ended = true;
    status(result, done);
    return true;
}

// ---- the stand-in keyguard and power --------------------------------------------------------------------------------

class Emitter {
    constructor() {
        this._handlers = new Map();
        this._next = 0;
    }

    connect(name, fn) {
        this._handlers.set(++this._next, [name, fn]);
        return this._next;
    }

    disconnect(id) {
        this._handlers.delete(id);
    }

    emit(name, ...args) {
        for (const [n, fn] of [...this._handlers.values()]) {
            if (n === name)
                fn(this, ...args);
        }
    }
}

class Keyguard extends Emitter {
    constructor() {
        super();
        this.showing = false;
        this.occludedBy = null;
        this._unlockingNow = false;
        this._secure = true;
        this._afterRestart = true;
        this._lockedDown = false;
        this.events = [];
        this.fingerprint = null;
    }

    lock() {
        this.showing = true;
        this.emit('changed');
    }

    // the right PIN: keyguard.js's _submit
    pin() {
        this._afterRestart = false;
        this.fingerprint.strongAuth();
        this._unlock();
    }

    _unlock() {
        this._unlockingNow = true;
        this.emit('unlocking');
        // the animation: the unlock ends a moment later
        GLib.timeout_add(GLib.PRIORITY_DEFAULT, 20, () => {
            this._unlockingNow = false;
            this._lockedDown = false;
            this.showing = false;
            this.emit('changed');
            return GLib.SOURCE_REMOVE;
        });
    }

    occlude(on) {
        this.occludedBy = on ? {} : null;
        this.emit('changed');
    }

    fingerprintMatched() {
        this.events.push('matched');
        this._unlock();
    }

    fingerprintRejected(lockedOut) {
        this.events.push(lockedOut ? 'rejected (locked out)' : 'rejected');
    }

    fingerprintHelp(text) {
        this.events.push(`help: ${text}`);
    }

    fingerprintChanged() {
    }

    take() {
        const events = this.events;
        this.events = [];
        return events;
    }
}

class Power extends Emitter {
    constructor() {
        super();
        this.state = 'awake';
    }

    get interactive() {
        return this.state === 'awake';
    }

    set(state) {
        this.state = state;
        this.emit('state-changed');
    }
}

// ---- the run --------------------------------------------------------------------------------------------------------

let clock = 1000;
const keyguard = new Keyguard();
const power = new Power();
let fp = new FingerprintUnlock({keyguard, power, bus: Gio.DBus.session, now: () => clock});
keyguard.fingerprint = fp;

// until the module has done what it does now (its calls answered, a stop's idle passed)
async function settle() {
    for (let quiet = 0, i = 0; quiet < 3 && i < 300; i++) {
        await sleep(10);
        quiet = fp._driving ? 0 : quiet + 1;
    }
}

// held and verifying, as fprintd sees it
const armed = () => !!fprintd.claimedBy && fprintd.verifying && fp.held;
const free = () => !fprintd.claimedBy && !fp.held;

async function step(fn) {
    fn();
    await settle();
}

try {
    // boot: the lock the session starts in, screen on
    await step(() => keyguard.lock());
    check('boot: fingerprints asked for at the lock', fprintd.count('ListEnrolledFingers') === 1 && fp.enrolled,
        JSON.stringify(fprintd.calls));
    check('boot: the device not held before the first PIN', free() && fprintd.count('Claim') === 0);
    check('boot: the PIN is needed after a restart', fp.reason === 'restart' && !fp.usable, fp.reason);
    await step(() => keyguard.pin());
    await sleep(40);
    check('boot: unlocked by the PIN, nothing held', free() && !keyguard.showing);

    // held: lock with the screen off, then wake
    await step(() => power.set('asleep'));
    await step(() => keyguard.lock());
    check('held: not while the screen is off', free());
    await step(() => power.set('awake'));
    check('held: held and verifying with the lock screen up and the screen on', armed() && fp.usable,
        JSON.stringify(fprintd));
    await step(() => power.set('dozing'));
    check('held: let go in the AOD', free());
    await step(() => power.set('awake'));
    check('held: again at the wake', armed());
    await step(() => keyguard.occlude(true));
    check('held: let go with an app over the lock screen', free());
    await step(() => keyguard.occlude(false));
    check('held: again when it goes', armed());

    // cancel: the stop's no-match is never a finger
    const claims = fprintd.count('Claim');
    for (let i = 0; i < 12; i++) {
        await step(() => power.set('asleep'));
        await step(() => power.set('awake'));
    }
    check('cancel: 12 screen off and on, each a VerifyStop with fprintd\'s verify-no-match',
        fprintd.count('VerifyStop') >= 12 && fprintd.count('Claim') === claims + 12, JSON.stringify(fprintd.calls.slice(-8)));
    check('cancel: none counted, none said', fp.failures === 0 && keyguard.take().length === 0, `${fp.failures}`);
    check('cancel: armed again after them', armed());

    // help: a retry is said, not counted
    touch('verify-retry-scan', false);
    await settle();
    touch('verify-finger-not-centered', false);
    await settle();
    const help = keyguard.take();
    check('help: a retry says Android\'s help, not counted',
        help[0] === 'help: Fingerprint not recognized. Try again.' && help[1] === 'help: Press firmly on the sensor' &&
        fp.failures === 0 && armed(), JSON.stringify(help));

    // a finger not recognized, then the screen off: the finger counts, the stop's no-match after it does not
    touch('verify-no-match', true);
    await settle();
    check('cancel: a finger not recognized counts, and the verify is armed again', fp.failures === 1 && armed());
    await step(() => power.set('asleep'));
    check('cancel: the screen off after it, its no-match not counted',
        fp.failures === 1 && JSON.stringify(keyguard.take()) === '["rejected"]' && free(), `${fp.failures}`);
    await step(() => power.set('awake'));
    // one whose status crosses the VerifyStop (sent by fprintd before the stop reached it) cannot be told from the
    // stop's own: it is taken for the stop's, never a "not recognized" the owner did not cause
    touch('verify-no-match', true);
    power.set('asleep');
    await settle();
    check('cancel: a status crossing the stop is the stop\'s', fp.failures === 1 && keyguard.take().length === 0 &&
        free(), `${fp.failures}`);
    await step(() => power.set('awake'));

    // lockout: 4 more make 5
    for (let i = 0; i < 3; i++) {
        touch();
        await settle();
        check(`lockout: not recognized ${fp.failures}, armed again`, armed());
    }
    touch();
    await settle();
    check('lockout: the 5th locks fingerprint out, the device let go',
        fp.failures === 5 && free() && fp.reason === 'lockout' && !fp.usable &&
        keyguard.take().at(-1) === 'rejected (locked out)', `${fp.failures} ${fp.reason}`);
    await step(() => power.set('asleep'));
    await step(() => power.set('awake'));
    check('lockout: not held at a wake during it', free());
    clock += TIMED_LOCKOUT_S - 1;
    await step(() => fp.lockoutEnded());
    check('lockout: still out 1 s before its 30 s', free());
    clock += 1;
    await step(() => fp.lockoutEnded());
    check('lockout: held again after 30 s', armed() && fp.usable);

    // 10, 15: timed again; 20: until the PIN
    for (let i = 6; i <= 19; i++) {
        touch();
        await settle();
        if (i % 5 === 0) {
            check(`lockout: ${i} locks out again for 30 s`, free() && fp.reason === 'lockout', `${fp.failures}`);
            clock += TIMED_LOCKOUT_S;
            await step(() => fp.lockoutEnded());
        }
    }
    check('lockout: 19 not recognized, armed', fp.failures === 19 && armed(), `${fp.failures}`);
    touch();
    await settle();
    clock += 3600;
    await step(() => fp.lockoutEnded());
    await step(() => power.set('asleep'));
    await step(() => power.set('awake'));
    check('lockout: the 20th until the PIN, an hour later too', free() && fp.reason === 'lockout' && !fp.usable);
    keyguard.take();
    await step(() => keyguard.pin());
    await sleep(40);
    check('lockout: the PIN starts the count again', fp.failures === 0);

    // match
    await step(() => keyguard.lock());
    check('match: armed at the next lock', armed());
    touch();
    await settle();
    touch();
    await settle();
    touch('verify-match');
    await settle();
    await sleep(40);
    check('match: unlocks, the count starts again, the device let go',
        JSON.stringify(keyguard.take()) === '["rejected","rejected","matched"]' && fp.failures === 0 && free() &&
        !keyguard.showing && fprintd.count('Release') === fprintd.count('Claim'));

    // 72 h after the last PIN; 1 s before is still fine
    clock += STRONG_AUTH_TIMEOUT_S - 1;  // the PIN was at this clock
    await step(() => keyguard.lock());
    check('72h: 1 s before 72 h without the PIN, held', armed() && fp.reason === null, `${fp.reason}`);
    clock += 1;
    await step(() => power.set('asleep'));
    await step(() => power.set('awake'));
    check('72h: at 72 h, the PIN is needed', free() && fp.reason === 'timeout' && !fp.usable, `${fp.reason}`);
    await step(() => keyguard.pin());
    await sleep(40);

    // lockdown
    keyguard._lockedDown = true;
    await step(() => keyguard.lock());
    check('lockdown: the PIN is needed', free() && fp.reason === 'lockdown');
    await step(() => keyguard.pin());
    await sleep(40);

    // unlocked: nothing held, nothing asked
    const asked = fprintd.count('ListEnrolledFingers');
    await step(() => power.set('asleep'));
    await step(() => power.set('awake'));
    check('held: nothing while unlocked', free() && fprintd.count('ListEnrolledFingers') === asked);

    // Swipe: nothing asked
    keyguard._secure = false;
    await step(() => keyguard.lock());
    check('none: Swipe asks nothing, holds nothing', free() && fprintd.count('ListEnrolledFingers') === asked);
    keyguard._secure = true;
    keyguard._unlock();
    await sleep(40);
    await settle();

    // no fingerprints: asked at each lock, never held
    fprintd.fingers = [];
    const claimsBefore = fprintd.count('Claim');
    await step(() => keyguard.lock());
    check('none: no fingerprints, never held', free() && !fp.enrolled && !fp.usable &&
        fprintd.count('Claim') === claimsBefore);
    keyguard._unlock();
    await sleep(40);
    fprintd.fingers = ['right-index-finger', 'right-thumb'];
    await step(() => keyguard.lock());
    check('none: one set up meanwhile is found at the next lock', armed());
    keyguard._unlock();
    await sleep(40);
    await settle();

    // another process holds the device: not held, not offered; tried again at the next screen on
    fprintd.claimedBy = ':1.999';
    await step(() => keyguard.lock());
    check('busy: another holder, not held, not offered', !armed() && fprintd.claimedBy === ':1.999' && !fp.usable &&
        fp.enrolled);
    fprintd.claimedBy = null;
    await step(() => power.set('awake'));
    check('busy: not asked again while the screen stays on', !armed());
    await step(() => power.set('asleep'));
    await step(() => power.set('awake'));
    check('busy: the next screen on holds it', armed() && fp.usable);
    keyguard._unlock();
    await sleep(40);
    await settle();

    // destroy while held
    await step(() => keyguard.lock());
    check('destroy: held before', armed());
    fp.destroy();
    await sleep(100);
    check('destroy: let go', !fprintd.claimedBy && !fprintd.verifying, JSON.stringify(fprintd));
    keyguard._unlock();
    await sleep(40);

    // no sensor: asked once, never again
    fprintd.present = false;
    fp = new FingerprintUnlock({keyguard, power, bus: Gio.DBus.session, now: () => clock});
    keyguard.fingerprint = fp;
    keyguard._afterRestart = false;
    const managerAsked = fprintd.count('GetDefaultDevice');
    await step(() => keyguard.lock());
    keyguard._unlock();
    await sleep(40);
    await step(() => keyguard.lock());
    check('none: no sensor asked about once, then never', fprintd.count('GetDefaultDevice') === managerAsked + 1 &&
        !fp.enrolled && free(), `${fprintd.count('GetDefaultDevice') - managerAsked}`);
    fp.destroy();
} catch (e) {
    logError(e);
    failures++;
}

print(failures ? `${failures} FAILED` : 'all passed');
System.exit(failures ? 1 : 0);
