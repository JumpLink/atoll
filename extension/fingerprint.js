// Fingerprint unlock on the lock screen, above fprintd's D-Bus API (net.reactivated.Fprint, the system bus), so any
// device fprintd has works the same. Settings adds and deletes the fingerprints (apps/settings/src/ns-fingerprint.c);
// this only verifies, and only while the lock screen is on the screen.
//
// When: the lock is a PIN or a pattern (Swipe asks nothing), the lock screen or its bouncer is showing with the
// screen on (power.js AWAKE: not asleep, not the AOD), no app's window over it, not unlocking; and Android's rules
// allow it (KeyguardUpdateMonitor, LockoutFrameworkImpl):
//   - the first unlock after a start needs the PIN or pattern: it is also what unlocks the login keyring
//     (pam_gnome_keyring). The keyguard's _afterRestart says so, and this has no strong unlock to go by before it:
//     a restart of the shell counts as a start, stricter than Android, never looser;
//   - after a lockdown (the power menu's) the PIN or pattern again;
//   - 72 hours after the last PIN or pattern (Android's strong auth timeout), counted on CLOCK_BOOTTIME, so that a
//     phone asleep the whole time still counts them;
//   - 5 fingers not recognized: none for 30 s, and again at 10 and 15; at 20 none until the PIN or pattern. A finger
//     recognized, or the PIN or pattern, starts the count again. The PIN's own lockout (secret.js) is apart from it:
//     a fingerprint still unlocks while the PIN pad waits out its count, as on Android.
// The device is held (Claim) only for that time, and let go the moment one of them ends: the screen going off (the
// power key: its press wakes the screen, and this arms then; nothing waits for a finger while the screen is off), the
// AOD, the unlock, an app over the lock screen. The sensor is powered only while fprintd holds it, and a verify left
// armed would keep it so: background drain is the owner's rule. A match unlocks the way a right PIN does
// (keyguard.js fingerprintMatched: the bouncer goes first if it is up).
//
// Whether there are fingerprints is asked at each lock (ListEnrolledFingers: fprintd's own files, the sensor stays
// off), so the device is never held for a phone with none; a phone with no sensor (NoSuchDevice) or no fprintd is
// not asked again while the shell runs, and its lock screen says nothing of fingerprints.
//
// fprintd's statuses: a verify-no-match with done is a finger not recognized, counted, except the one VerifyStop
// gives an armed verify (fprintd ends a cancelled verify that way, the POCO's too): every stop here is this module's
// own call, _stopping is set before it is sent, and a status that comes while it is stopping is the stop's, never
// counted (fprintd sends the status before its answer to VerifyStop, and D-Bus keeps their order). The retries (done
// false) are help, not counted. A done status needs VerifyStop before the next VerifyStart. NoEnrolledPrints: nothing
// to arm until the next lock. verify-disconnected and verify-unknown-error: the device is let go, and not tried
// again until the next lock.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

import {N_} from './l10n.js';

const FP = 'net.reactivated.Fprint';
const MANAGER = '/net/reactivated/Fprint/Manager';
const IMANAGER = 'net.reactivated.Fprint.Manager';
const IDEVICE = 'net.reactivated.Fprint.Device';
const ERROR = 'net.reactivated.Fprint.Error.';
// no fprintd to ask, or no sensor: nothing to ask again
const ABSENT = ['org.freedesktop.DBus.Error.ServiceUnknown', 'org.freedesktop.DBus.Error.NameHasNoOwner',
    'org.freedesktop.DBus.Error.Spawn.ServiceNotFound', 'org.freedesktop.DBus.Error.UnknownMethod',
    `${ERROR}NoSuchDevice`];

// LockoutFrameworkImpl: MAX_FAILED_ATTEMPTS_LOCKOUT_TIMED, its 30 s, MAX_FAILED_ATTEMPTS_LOCKOUT_PERMANENT
export const TIMED_ATTEMPTS = 5;
export const TIMED_LOCKOUT_S = 30;
export const PERMANENT_ATTEMPTS = 20;
// DevicePolicyManager's default strong auth timeout: the PIN or pattern again after this long without it
export const STRONG_AUTH_TIMEOUT_S = 72 * 3600;
// a call that holds the shell's lock screen: never longer than this
const CALL_TIMEOUT_MS = 10000;

// help for a retry, as Android's keyguard says the HAL's acquired messages (FingerprintManager's strings)
const HELP = {
    // android: Framework fingerprint_acquired_too_fast
    'verify-swipe-too-short': N_('Press firmly on the sensor'),
    'verify-too-fast': N_('Press firmly on the sensor'),
    // android: Framework fingerprint_acquired_partial
    'verify-finger-not-centered': N_('Press firmly on the sensor'),
};
// android: Framework fingerprint_acquired_insufficient
const HELP_OTHER = N_('Fingerprint not recognized. Try again.');

// the help line for a verify status that is a retry (done false), untranslated; null for any other
export function verifyHelp(status, done) {
    if (done || !status?.startsWith('verify-') || status === 'verify-match' || status === 'verify-no-match')
        return null;
    return HELP[status] ?? HELP_OTHER;
}

// seconds on CLOCK_BOOTTIME (suspend included): /proc/uptime
export function boottime() {
    try {
        const [, bytes] = GLib.file_get_contents('/proc/uptime');
        return parseFloat(new TextDecoder().decode(bytes));
    } catch {
        return GLib.get_monotonic_time() / 1e6;
    }
}

function fprintError(e, name) {
    return Gio.DBusError.get_remote_error(e) === `${ERROR}${name}`;
}

export class FingerprintUnlock {
    // keyguard: keyguard.js's Keyguard (showing, occludedBy, _unlockingNow, _secure, _afterRestart, _lockedDown,
    // connect('changed' | 'unlocking'), and fingerprintMatched(), fingerprintRejected(lockedOut),
    // fingerprintHelp(text), fingerprintChanged()); power: power.js's Power (interactive, connect('state-changed'));
    // bus: the system bus; now(): seconds on CLOCK_BOOTTIME
    constructor({keyguard, power, bus = Gio.DBus.system, now = boottime}) {
        this._keyguard = keyguard;
        this._power = power;
        this._bus = bus;
        this._now = now;
        // the device's path once fprintd named it
        this._path = null;
        // what fprintd holds for this process, as this module asked for it
        this._claimed = false;
        this._verifying = false;     // VerifyStart answered, the verify not stopped
        this._stopping = false;      // VerifyStop asked: whatever status comes meanwhile is the stop's
        this._done = false;          // the verify gave a done status: VerifyStop before the next one
        this._driving = false;
        this._again = false;
        // Android's rules
        this._failures = 0;
        this._timedUntil = 0;        // CLOCK_BOOTTIME seconds; 0 for none
        this._permanent = false;
        this._lastStrong = null;     // the last PIN or pattern, CLOCK_BOOTTIME seconds; none since the start
        this._timedId = 0;
        // this lock's: whether there are fingerprints (null: not asked yet), a device that failed
        this._enrolled = null;
        this._broken = false;
        this._busy = false;          // another process held the device (AlreadyInUse): tried again at the screen on
        this._absent = false;        // no fprintd or no sensor: for as long as the shell runs
        this._wasShowing = keyguard.showing;
        this._statusId = 0;

        this._keyguardIds = [
            keyguard.connect('changed', () => this._keyguardChanged()),
            keyguard.connect('unlocking', () => this.sync()),
        ];
        this._powerId = power?.connect('state-changed', () => this._powerChanged()) ?? 0;
        this.sync();
    }

    // a fingerprint can unlock now: the bouncer says "Unlock with PIN or fingerprint"
    get usable() {
        return this._enrolled === true && !this._broken && !this._busy && this._allowed && !this._lockedOut;
    }

    // fingerprints are set up (as far as this lock has seen): what says the bouncer's lines about fingerprint at all
    get enrolled() {
        return this._enrolled === true;
    }

    // why the PIN or pattern is needed now, for the bouncer's second line: 'restart', 'lockdown', 'timeout',
    // 'lockout', or null
    get reason() {
        if (this._lastStrong === null || this._keyguard._afterRestart)
            return 'restart';
        if (this._keyguard._lockedDown)
            return 'lockdown';
        if (this._now() - this._lastStrong >= STRONG_AUTH_TIMEOUT_S)
            return 'timeout';
        if (this._lockedOut)
            return 'lockout';
        return null;
    }

    get failures() {
        return this._failures;
    }

    // fprintd holds the device for this process
    get held() {
        return this._claimed;
    }

    get _lockedOut() {
        return this._permanent || this._now() < this._timedUntil;
    }

    get _allowed() {
        const kg = this._keyguard;
        return this._lastStrong !== null && !kg._afterRestart && !kg._lockedDown &&
            this._now() - this._lastStrong < STRONG_AUTH_TIMEOUT_S;
    }

    // the PIN or pattern unlocked the phone: Android's strong auth. The count starts again, the lockouts end.
    strongAuth() {
        this._lastStrong = this._now();
        this._failures = 0;
        this._timedUntil = 0;
        this._permanent = false;
        if (this._timedId)
            GLib.source_remove(this._timedId);
        this._timedId = 0;
        this._keyguard.fingerprintChanged?.();
    }

    _wanted() {
        const kg = this._keyguard;
        return kg.showing && (this._power?.interactive ?? true) && !kg.occludedBy && !kg._unlockingNow &&
            kg._secure && this._enrolled === true && !this._broken && !this._busy && this._allowed && !this._lockedOut;
    }

    // whether there are fingerprints is still to be asked for this lock
    get _toAsk() {
        const kg = this._keyguard;
        return kg.showing && kg._secure && !kg._unlockingNow && this._enrolled === null && !this._absent;
    }

    _keyguardChanged() {
        // a new lock: whether there are fingerprints is asked again, a failed device tried again
        if (this._keyguard.showing && !this._wasShowing) {
            this._enrolled = null;
            this._broken = false;
            this._busy = false;
        }
        this._wasShowing = this._keyguard.showing;
        this.sync();
    }

    _powerChanged() {
        // the screen off: a device another process held is tried again at the next screen on
        if (!(this._power?.interactive ?? true))
            this._busy = false;
        this.sync();
    }

    // holds the device and verifies, or lets it go, as _wanted() says; one step at a time
    sync() {
        if (this._destroyed)
            return;
        if (this._driving) {
            this._again = true;
            return;
        }
        this._drive().catch(e => logError(e, 'vibeos: fingerprint'));
    }

    async _drive() {
        this._driving = true;
        try {
            do {
                this._again = false;
                const want = this._wanted() && !this._destroyed;
                if (this._done || (this._verifying && !want))
                    await this._stop();
                else if (!this._claimed && this._toAsk)
                    await this._list();
                else if (want && !this._claimed)
                    await this._claim();
                else if (want && !this._verifying)
                    await this._start();
                else if (!want && this._claimed)
                    await this._release();
                else
                    break;
            } while (true);
        } finally {
            this._driving = false;
        }
    }

    _call(method, params = null, path = this._path, iface = IDEVICE) {
        return new Promise((resolve, reject) => {
            this._bus.call(FP, path, iface, method, params, null, Gio.DBusCallFlags.NONE, CALL_TIMEOUT_MS, null,
                (bus, res) => {
                    try {
                        resolve(bus.call_finish(res));
                    } catch (e) {
                        reject(e);
                    }
                });
        });
    }

    // the device fprintd uses, and its statuses
    async _device() {
        const [path] = (await this._call('GetDefaultDevice', null, MANAGER, IMANAGER)).deep_unpack();
        this._path = path;
        this._statusId = this._bus.signal_subscribe(FP, IDEVICE, 'VerifyStatus', path, null,
            Gio.DBusSignalFlags.NONE, (_bus, _sender, _path, _iface, _signal, params) =>
                this._status(...params.deep_unpack()));
    }

    // whether this user has fingerprints: fprintd reads its own files for it, the sensor is not touched
    async _list() {
        try {
            if (!this._path)
                await this._device();
            const [fingers] = (await this._call('ListEnrolledFingers', new GLib.Variant('(s)', ['']))).deep_unpack();
            this._enrolled = fingers.length > 0;
        } catch (e) {
            this._enrolled = false;
            if (ABSENT.includes(Gio.DBusError.get_remote_error(e)))
                this._absent = true;
            else if (!fprintError(e, 'NoEnrolledPrints'))
                console.log(`vibeos: fingerprint: ListEnrolledFingers: ${e.message}`);
        }
        this._keyguard.fingerprintChanged?.();
    }

    async _claim() {
        try {
            await this._call('Claim', new GLib.Variant('(s)', ['']));
            this._claimed = true;
        } catch (e) {
            // the device held by another process (Settings' enrolment, fprintd-verify; GDM's own fingerprint
            // conversation would be one, which the session's settings turn off): again at the next screen on. Gone
            // or failing: nothing for this lock.
            console.log(`vibeos: fingerprint: no claim: ${e.message}`);
            if (fprintError(e, 'AlreadyInUse'))
                this._busy = true;
            else
                this._broken = true;
            this._keyguard.fingerprintChanged?.();
        }
    }

    async _start() {
        try {
            await this._call('VerifyStart', new GLib.Variant('(s)', ['any']));
            this._verifying = true;
        } catch (e) {
            if (fprintError(e, 'NoEnrolledPrints'))
                this._enrolled = false;
            else {
                console.log(`vibeos: fingerprint: VerifyStart: ${e.message}`);
                this._broken = true;
            }
            this._keyguard.fingerprintChanged?.();
        }
    }

    // VerifyStop: after a done status (fprintd wants it before the next start), or to cancel an armed verify. The
    // cancel's verify-no-match comes while _stopping holds, and is the stop's.
    async _stop() {
        this._stopping = true;
        try {
            await this._call('VerifyStop');
        } catch (e) {
            if (!fprintError(e, 'NoActionInProgress'))
                console.log(`vibeos: fingerprint: VerifyStop: ${e.message}`);
        } finally {
            this._verifying = false;
            this._done = false;
            // a status still on its way from before the stop's answer is the stop's too: let it pass first
            await new Promise(resolve => GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
                resolve();
                return GLib.SOURCE_REMOVE;
            }));
            this._stopping = false;
        }
    }

    async _release() {
        try {
            await this._call('Release');
        } catch (e) {
            console.log(`vibeos: fingerprint: Release: ${e.message}`);
        }
        this._claimed = false;
    }

    _status(result, done) {
        // only a verify of this module's that is running: never the stop's no-match
        if (!this._verifying || this._stopping || this._done)
            return;
        if (result === 'verify-match') {
            this._done = true;
            this._failures = 0;
            // the unlock starts (keyguard 'unlocking'), which lets the device go
            this._keyguard.fingerprintMatched();
            this.sync();
            return;
        }
        if (result === 'verify-no-match' && done) {
            this._done = true;
            this._fail();
            this.sync();
            return;
        }
        if (done) {
            // verify-disconnected, verify-unknown-error: let go, not tried again this lock
            this._done = true;
            this._broken = true;
            console.log(`vibeos: fingerprint: ${result}`);
            this._keyguard.fingerprintChanged?.();
            this.sync();
            return;
        }
        const help = verifyHelp(result, done);
        if (help)
            this._keyguard.fingerprintHelp?.(help);
    }

    // a finger not recognized: counted; at 5, 10 and 15 a 30 s lockout, at 20 none until the PIN or pattern
    _fail() {
        this._failures++;
        if (this._failures >= PERMANENT_ATTEMPTS) {
            this._permanent = true;
        } else if (this._failures % TIMED_ATTEMPTS === 0) {
            this._timedUntil = this._now() + TIMED_LOCKOUT_S;
            if (this._timedId)
                GLib.source_remove(this._timedId);
            this._timedId = GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, TIMED_LOCKOUT_S, () => {
                this._timedId = 0;
                this._keyguard.fingerprintChanged?.();
                this.sync();
                return GLib.SOURCE_REMOVE;
            });
        }
        this._keyguard.fingerprintRejected(this._lockedOut);
    }

    // for a test: the lockout's end, as if its 30 s had passed
    lockoutEnded() {
        if (this._timedId)
            GLib.source_remove(this._timedId);
        this._timedId = 0;
        this._keyguard.fingerprintChanged?.();
        this.sync();
    }

    destroy() {
        this._destroyed = true;
        for (const id of this._keyguardIds)
            this._keyguard.disconnect(id);
        if (this._powerId)
            this._power.disconnect(this._powerId);
        if (this._timedId)
            GLib.source_remove(this._timedId);
        this._timedId = 0;
        if (this._statusId)
            this._bus.signal_unsubscribe(this._statusId);
        this._statusId = 0;
        // let go of the device whatever is under way (fprintd also lets go once this process leaves the bus)
        if (this._claimed && this._path) {
            const path = this._path;
            const release = () => this._bus.call(FP, path, IDEVICE, 'Release', null, null, Gio.DBusCallFlags.NONE,
                -1, null, null);
            if (this._verifying)
                this._bus.call(FP, path, IDEVICE, 'VerifyStop', null, null, Gio.DBusCallFlags.NONE, -1, null,
                    () => release());
            else
                release();
        }
    }
}
