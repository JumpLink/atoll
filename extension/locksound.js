// The lock screen's sounds on a tablet, as LineageOS plays them there (SystemUI's KeyguardViewMediator playSounds): its
// Lock.ogg as the tablet locks and its Unlock.ogg as the user unlocks it, vibeos-sounds' ($datadir/sounds/vibeos/ui).
// Settings > Sound and vibration > Screen locking sound turns both off (vibeos.Shell lockscreen-sounds, on by default,
// as Android's lockscreen_sounds_enabled). A phone plays neither (owner, 2026-11-30: tablets only).
//
// When, by keyguard.js's `showing` and its 'changed':
//  - the lock sound as it turns true: the power key, the screen timeout, the cover closing, the screen saver's Lock,
//    the power menu's Lockdown. (Android plays it from onStartedGoingToSleep when a lock is pending, so a Lockdown
//    there, which leaves the screen on, is silent.)
//  - the unlock sound as it turns false, once the lock screen has gone, with the screen on (Android's
//    onKeyguardExitFinished, mShowing && mDeviceInteractive): a PIN, a pattern, a swipe with no secret, an app a key
//    opens through the unlock.
//  - neither for the lock the session starts in (boot, a login, the shell starting again: the extension locks at start,
//    and started() comes after that lock); for the screen waking to the lock screen, or going off over it (showing
//    stays true); for an app's window over the lock screen (an alarm, a call: still locked); and a lock or an unlock
//    sounds once: a sound still playing stops when the next one starts (Android's SoundPool of one stream).
//
// A tablet: units.js's rule, a smallest width of 600 dp or more, of the device's own panel (deviceIsTablet()), so a
// phone docked to a TV stays a phone. Asked at each lock and unlock: a display-size change can make one the other.
//
// How loud: Android's config_lockSoundVolumeDb, -6 dB under the UI sounds' stream (SoundPool's volume 10^(-6/20) on
// it), here libcanberra's canberra.volume on the event stream the shell's other sounds play on. Nothing here sets a
// volume or moves a stream.
//
// Silent, as the notifications' sounds are (notifysound.js quiet()): in feedbackd's Vibrate and Mute modes, in Do Not
// Disturb, during a call, a ringing one too; and as the keyboard's click is (sounds.js silence()): while the output or
// the event stream is muted or at zero (Android: the UI sounds' stream muted).
//
// Played with the keyboard click's player (sounds.js Player: libcanberra through GSound), never waited for, as a stream
// of its own from the file (8 KB), not from the server's sample cache: pipewire-pulse plays a cached sample at full
// whatever canberra.volume says (tests/sounds-pipewire.sh measured it: the same peak at 0, -6 and -20 dB), and a stream
// takes it. The play is sent from an idle after the lock or unlock, never from inside it: going to sleep, the outputs
// going off and the device's own sleep take no turn from it. Nothing here keeps the device awake: no inhibitor, no
// timer once the sound is sent, and a sleep that comes while it plays does not wait for it (VibeOS's sleep daemons
// suspend once nothing has played for seconds: the S5e 120 s after its panel went off).
//
// The flag file $XDG_RUNTIME_DIR/vibeos-sound-log (or VIBEOS_SOUND_LOG=1) logs each one, as sounds.js's sounds.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

import {FlagFile} from './flagfile.js';
import {quiet} from './notifysound.js';
import {SCHEMA, silence} from './sounds.js';

export const LOCK_SOUNDS_KEY = 'lockscreen-sounds';
// Android's config_lockSoundVolumeDb (frameworks/base, core/res/res/values/config.xml)
export const LOCK_SOUND_DB = -6;
export const LOCK = 'lock';
export const UNLOCK = 'unlock';

const FILES = {[LOCK]: 'Lock.ogg', [UNLOCK]: 'Unlock.ogg'};
const NAMES = {[LOCK]: 'Screen lock', [UNLOCK]: 'Screen unlock'};
const FEEDBACKD_SCHEMA = 'org.sigxcpu.feedbackd';
const DESKTOP_NOTIFICATIONS = 'org.gnome.desktop.notifications';

// vibeos-sounds' file for @what (LOCK or UNLOCK) in @dirs (data dirs, the first that has it), or null
export function lockSoundFile(what, dirs = GLib.get_system_data_dirs()) {
    for (const dir of dirs) {
        const path = GLib.build_filenamev([dir, 'sounds', 'vibeos', 'ui', FILES[what]]);
        if (GLib.file_test(path, GLib.FileTest.IS_REGULAR))
            return path;
    }
    return null;
}

// what libcanberra plays for @what from @file: an event sound at LOCK_SOUND_DB, from the file and never from the
// server's cache (which would play it at full)
export function lockSoundAttrs(what, file) {
    return {
        'event.id': `vibeos-${what}`,
        'media.filename': file,
        'media.role': 'event',
        'media.name': NAMES[what],
        'canberra.cache-control': 'never',
        'canberra.volume': String(LOCK_SOUND_DB),
    };
}

// why a lock or unlock sound is not played, or null. @tablet the device is one, @enabled the switch, @profile
// feedbackd's, @dnd Do Not Disturb, @inCall, @streams the streams it would play on (each with is_muted and volume)
export function lockSilence({tablet, enabled, profile = 'full', dnd = false, inCall = false, streams = []}) {
    if (!tablet)
        return 'not a tablet';
    if (!enabled)
        return 'switched off';
    return quiet({profile, dnd, inCall}) ?? silence({profile, inCall, streams});
}

export class LockSounds {
    // Everything but @keyguard can be replaced, for the tests: @keyguard keyguard.js's Keyguard (showing, 'changed');
    // @sounds sounds.js's Sounds ({player, inCall, streams()}); @settings vibeos.Shell's; @notifications
    // org.gnome.desktop.notifications'; @feedbackd feedbackd's; @tablet () => whether the device is a tablet;
    // @interactive () => whether the screen is on; @dirs the data dirs; @log a function that takes a line
    constructor({keyguard, sounds, settings, notifications, feedbackd, tablet, interactive, dirs, log} = {}) {
        const source = Gio.SettingsSchemaSource.get_default();
        const lookup = id => source?.lookup(id, true) ? new Gio.Settings({schema_id: id}) : null;
        this._keyguard = keyguard;
        this._sounds = sounds;
        this._settings = settings === undefined ? lookup(SCHEMA) : settings;
        this._notifications = notifications === undefined ? lookup(DESKTOP_NOTIFICATIONS) : notifications;
        this._feedbackd = feedbackd === undefined ? lookup(FEEDBACKD_SCHEMA) : feedbackd;
        this._tablet = tablet ?? (() => false);
        this._interactive = interactive ?? (() => true);
        this._dirs = dirs ?? null;
        this._flag = log ? null : new FlagFile('vibeos-sound-log');
        this._log = log ?? (line => {
            if (this._flag.on || GLib.getenv('VIBEOS_SOUND_LOG'))
                console.log(`vibeos-sound: ${line}`);
        });
        this._started = false;
        this._destroyed = false;
        this._locked = !!keyguard.showing;
        this._idleId = 0;               // a sound to send, once the lock or unlock is done
        this._cancellable = null;       // the sound sent last, while it plays
        this._serial = 0;               // counts _stop()s: a play that waited for the player is dropped after one
        this._changedId = keyguard.connect('changed', () => this._sync());
    }

    // The lock the session starts in is behind (extension.js calls this after it): from now on a lock or an unlock
    // sounds
    started() {
        if (this._destroyed)
            return;
        this._started = true;
        this._locked = !!this._keyguard.showing;
    }

    get _dataDirs() {
        return this._dirs ?? GLib.get_system_data_dirs();
    }

    _enabled() {
        const s = this._settings;
        return s?.settings_schema?.has_key(LOCK_SOUNDS_KEY) ? s.get_boolean(LOCK_SOUNDS_KEY) : true;
    }

    _sync() {
        const locked = !!this._keyguard.showing;
        if (locked === this._locked || this._destroyed)
            return;
        this._locked = locked;
        if (this._started)
            this._sound(locked ? LOCK : UNLOCK);
    }

    _sound(what) {
        const t0 = GLib.get_monotonic_time();
        // one at a time: whatever is waiting or playing stops (a lock the unlock comes right after)
        this._stop();
        let reason = null;
        if (what === UNLOCK && !this._interactive())
            reason = 'screen off';
        reason ??= lockSilence({
            tablet: this._tablet(),
            enabled: this._enabled(),
            profile: this._feedbackd?.get_string('profile') ?? 'full',
            dnd: this._notifications ? !this._notifications.get_boolean('show-banners') : false,
            inCall: this._sounds.inCall,
            streams: this._sounds.streams(),
        });
        const file = reason ? null : lockSoundFile(what, this._dataDirs);
        if (!reason && !file)
            reason = 'not installed';
        if (reason) {
            this._log(`${what} t=${t0} silent (${reason})`);
            return;
        }
        const serial = this._serial;
        this._idleId = GLib.idle_add(GLib.PRIORITY_DEFAULT_IDLE, () => {
            this._idleId = 0;
            this._play(what, file, t0, serial).catch(e => console.warn(`vibeos: ${what} sound: ${e.message}`));
            return GLib.SOURCE_REMOVE;
        });
    }

    async _play(what, file, t0, serial) {
        const player = this._sounds.player;
        if (!await player.load() || this._destroyed || serial !== this._serial)
            return;
        const cancellable = new Gio.Cancellable();
        this._cancellable = cancellable;
        const sent = player.play(lockSoundAttrs(what, file), error => {
            if (this._cancellable === cancellable)
                this._cancellable = null;
            const how = cancellable.is_cancelled() ? ' stopped' : error ? ` error ${error.message}` : '';
            this._log(`${what} t=${t0} done t=${GLib.get_monotonic_time()}${how}`);
        }, cancellable);
        if (!sent && this._cancellable === cancellable)
            this._cancellable = null;
        this._log(`${what} t=${t0} play ${sent ? 'sent' : 'not sent'} ${file} t=${GLib.get_monotonic_time()}`);
    }

    _stop() {
        this._serial++;
        if (this._idleId)
            GLib.source_remove(this._idleId);
        this._idleId = 0;
        this._cancellable?.cancel();
        this._cancellable = null;
    }

    destroy() {
        this._destroyed = true;
        this._stop();
        if (this._changedId)
            this._keyguard.disconnect(this._changedId);
        this._changedId = 0;
        this._flag?.destroy();
    }
}
