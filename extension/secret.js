// The owner's secret, one for the lock screen (keyguard.js) and the shell's admin prompts (authprompt.js): whether there
// is one, how it is asked for, and the count of wrong attempts.
//
// Whether: the screen lock's Swipe is root's state, the user in the group vibeos-swipe (vibeos-set-screen-lock, which
// Settings runs after the current PIN or pattern), which polkit follows as well (45-vibeos-swipe.rules: with Swipe,
// installing and removing software and the settings Settings changes ask nothing). It is read from /etc/group, where
// gpasswd writes it, and followed as that file changes. vibeos.Shell lock-type, which the user can write, only says how
// the secret is asked for: the pattern or the PIN pad. Its "swipe" counts only on a system without that group (one
// whose vibeos-daemons is older), where it is all there is.
//
// How: the form the password has as root keeps it, /var/lib/vibeos/screen-lock/USER ("pin" or "pattern"), which
// vibeos-set-own-password writes as Settings sets a PIN or pattern; lock-type only where that file is not (a password
// set before it was, or by passwd). lock-type can say PIN while the password is a pattern (the S20, 12-05); root's
// file cannot. With Swipe the password stays, and so does that file: an admin prompt polkit still asks for (a package
// from a file) asks for that secret in its form, or in a password field without the file (formBeforeSwipe).
//
// The count: wrong attempts are throttled as the AOSP gatekeeper does (lockoutSeconds), one count for the lock screen
// and every prompt, so a prompt is no way around the lock screen's lockout. It is kept across restarts in
// ~/.local/state/vibeos/keyguard.json, with the length of the last PIN that unlocked (Android 14's auto-confirm).
//
// The check: the lock screen's goes through vibeos-auth and PAM (check()); a prompt's through polkit's own helper,
// which is what polkitd believes. Either way the result is counted here (succeeded(), failed()).
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

Gio._promisify(Gio.Subprocess.prototype, 'communicate_utf8_async');
Gio._promisify(Gio.File.prototype, 'replace_contents_async');

export const SWIPE_GROUP = 'vibeos-swipe';
const GP_AUTH = ['/usr/local/libexec/vibeos-auth', '/usr/libexec/vibeos-auth'];
// root's record of the password's form, a file per user (vibeos-set-own-password)
const FORM_DIR = '/var/lib/vibeos/screen-lock';
// auto-confirm: the shortest PIN it is offered for
export const MIN_AUTO_CONFIRM = 6;

// the AOSP gatekeeper's retry timeout after n failures, s
export function lockoutSeconds(n) {
    if (n < 5)
        return 0;
    if (n < 11)
        return n === 5 || n === 10 ? 30 : 0;
    if (n < 30)
        return 30;
    if (n < 140)
        return 30 * 2 ** Math.floor((n - 30) / 10);
    return 86400;
}

// @text an /etc/group: 1 when @user is a member of vibeos-swipe, 0 when not, -1 when there is no such group
export function swipeMember(text, user) {
    for (const line of text.split('\n')) {
        const fields = line.split(':');
        if (fields[0] !== SWIPE_GROUP || fields.length < 4)
            continue;
        return fields[3].split(',').map(m => m.trim()).includes(user) ? 1 : 0;
    }
    return -1;
}

function vibeosSettings() {
    const schema = Gio.SettingsSchemaSource.get_default()?.lookup('vibeos.Shell', true);
    return schema?.has_key('lock-type') ? new Gio.Settings({settings_schema: schema}) : null;
}

// 'changed' (connect(), disconnect()): whether there is a secret, or how it is asked for, changed
export class OwnerSecret {
    // groupFile, stateFile, helpers, user, settings: the test's stand-ins
    constructor({groupFile = '/etc/group', stateFile = null, helpers = GP_AUTH, user = GLib.get_user_name(),
        settings = undefined, formDir = FORM_DIR} = {}) {
        this._groupFile = groupFile;
        this._formDir = formDir;
        this._stateFile = stateFile ??
            GLib.build_filenamev([GLib.get_user_state_dir(), 'vibeos', 'keyguard.json']);
        this._helpers = helpers;
        this._user = user;
        this._settings = settings === undefined ? vibeosSettings() : settings;
        this._handlers = new Map();
        this._nextHandler = 1;
        this._saving = null;
        this._dirty = false;
        this.failures = 0;
        this.lockedUntil = 0;       // realtime, ms
        this.pinLength = 0;
        this._loadThrottle();
        this._swipe = this._readSwipe();
        this._settingsId = this._settings?.connect('changed::lock-type', () => this._emit()) ?? 0;
        // gpasswd writes a new file and renames it over the old one: the directory's watch sees it
        try {
            this._monitor = Gio.File.new_for_path(groupFile).monitor_file(Gio.FileMonitorFlags.WATCH_MOVES, null);
            this._monitor.connect('changed', () => this._groupChanged());
        } catch (e) {
            this._monitor = null;
            logError(e, `vibeos: cannot follow ${groupFile}`);
        }
    }

    connect(signal, handler) {
        const id = this._nextHandler++;
        this._handlers.set(id, handler);
        return id;
    }

    disconnect(id) {
        this._handlers.delete(id);
    }

    _emit() {
        for (const handler of [...this._handlers.values()]) {
            try {
                handler(this);
            } catch (e) {
                logError(e, 'vibeos: the owner secret');
            }
        }
    }

    _readSwipe() {
        try {
            const [, bytes] = GLib.file_get_contents(this._groupFile);
            return swipeMember(new TextDecoder().decode(bytes), this._user);
        } catch (e) {
            // no file to read: as without the group
            return -1;
        }
    }

    _groupChanged() {
        const swipe = this._readSwipe();
        if (swipe === this._swipe)
            return;
        this._swipe = swipe;
        console.log(`vibeos: the screen lock is ${swipe > 0 ? 'Swipe' : swipe === 0 ? 'a PIN or pattern'
            : 'lock-type (no vibeos-swipe group)'}`);
        this._emit();
    }

    // 1, 0 or -1, as swipeMember(); read again at once by refresh() (a test, or a change this process made)
    get swipe() {
        return this._swipe;
    }

    refresh() {
        this._groupChanged();
    }

    get _type() {
        return this._settings?.get_string('lock-type') ?? 'pin';
    }

    // the lock screen asks for a secret, and so does every admin prompt: only Swipe as root has it says no
    get secure() {
        if (this._swipe >= 0)
            return this._swipe === 0;
        return this._type !== 'swipe';
    }

    // the password's form as root keeps it: 'pin', 'pattern', or null without root's file. Read each time it is
    // asked for: Settings changes it through its helper, which tells this process nothing
    get form() {
        try {
            const [, bytes] = GLib.file_get_contents(GLib.build_filenamev([this._formDir, this._user]));
            const form = new TextDecoder().decode(bytes).trim();
            return form === 'pin' || form === 'pattern' ? form : null;
        } catch (e) {
            return null;
        }
    }

    // how the secret is asked for: root's form, else lock-type: the pattern by name, anything else the PIN pad
    get kind() {
        return this.form ?? (this._type === 'pattern' ? 'pattern' : 'pin');
    }

    // how an admin prompt asks with Swipe, for the password the phone had before it: in root's form, else a password
    // field ('password'), as that may be a PIN or a pattern's digits or anything passwd set
    get formBeforeSwipe() {
        return this.form ?? 'password';
    }

    get lockedOut() {
        return this.lockedUntil > Date.now();
    }

    // whole seconds of a lockout left
    get secondsLeft() {
        return Math.max(0, Math.round((this.lockedUntil - Date.now()) / 1000));
    }

    // vibeos-auth's answer for @secret: 0 right, 1 wrong, 2 not checked (no helper, PAM could not run). Not counted:
    // succeeded() and failed() do that
    async check(secret) {
        const helper = this._helpers.find(p => GLib.file_test(p, GLib.FileTest.IS_EXECUTABLE));
        if (!helper) {
            log('vibeos: no vibeos-auth to check the lock screen secret with');
            return 2;
        }
        try {
            const proc = Gio.Subprocess.new([helper],
                Gio.SubprocessFlags.STDIN_PIPE | Gio.SubprocessFlags.STDOUT_SILENCE | Gio.SubprocessFlags.STDERR_SILENCE);
            await proc.communicate_utf8_async(`${secret}\n`, null);
            return proc.get_if_exited() ? proc.get_exit_status() : 2;
        } catch (e) {
            logError(e, 'vibeos: vibeos-auth');
            return 2;
        }
    }

    // the right secret: the count starts again; a PIN (@kind 'pin') of digits only, long enough, is the length
    // auto-confirm goes by
    succeeded(secret, kind) {
        this.failures = 0;
        this.lockedUntil = 0;
        if (kind === 'pin')
            this.pinLength = /^[0-9]+$/.test(secret) && secret.length >= MIN_AUTO_CONFIRM ? secret.length : 0;
        return this._saveThrottle();
    }

    // a wrong one: counted; the lockout it brings, s (0 for none)
    failed() {
        this.failures++;
        const timeout = lockoutSeconds(this.failures);
        this.lockedUntil = timeout ? Date.now() + timeout * 1000 : 0;
        this._saveThrottle();
        return timeout;
    }

    _loadThrottle() {
        try {
            const [, bytes] = GLib.file_get_contents(this._stateFile);
            const {failures, until, pinLength} = JSON.parse(new TextDecoder().decode(bytes));
            this.failures = failures | 0;
            this.lockedUntil = Number(until) || 0;
            this.pinLength = pinLength | 0;
        } catch (e) {
        }
    }

    // the count as it is now, on disk: one write at a time, so two wrong ones in a row can never land in the wrong
    // order and leave the first on disk; resolves once the latest is written
    _saveThrottle() {
        this._dirty = true;
        this._saving ??= this._writeThrottle().finally(() => (this._saving = null));
        return this._saving;
    }

    async _writeThrottle() {
        const file = Gio.File.new_for_path(this._stateFile);
        try {
            file.get_parent().make_directory_with_parents(null);
        } catch (e) {
        }
        while (this._dirty) {
            this._dirty = false;
            try {
                const data = JSON.stringify({failures: this.failures, until: this.lockedUntil,
                    pinLength: this.pinLength});
                // eslint-disable-next-line no-await-in-loop
                await file.replace_contents_async(new TextEncoder().encode(data), null, false,
                    Gio.FileCreateFlags.PRIVATE | Gio.FileCreateFlags.REPLACE_DESTINATION, null);
            } catch (e) {
                logError(e, 'vibeos: keyguard state');
            }
        }
    }

    destroy() {
        this._monitor?.cancel();
        this._monitor = null;
        if (this._settingsId)
            this._settings.disconnect(this._settingsId);
        this._settingsId = 0;
        this._handlers.clear();
    }
}
