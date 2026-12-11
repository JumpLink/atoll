// The first PIN of a freshly installed phone. The image carries the account password VibeOS's README publishes, so
// until the owner has chosen one of their own, everyone who read that README knows how to unlock the phone — and a
// lock screen that asks for the current secret first would teach that password as the PIN.
//
// image/system.sh writes "first" into /var/lib/atoll/screen-lock/<user> before the image has ever run, and while the
// file says that, this part puts a dialog over the lock screen with no way out but choosing a PIN: the lock screen's
// own prompt is behind the modal grab, so the published password never reaches PAM.
//
// The PIN is typed twice and set with `pkexec /usr/libexec/atoll-set-own-password`, whose input is an empty current
// secret and the new one. The helper takes an empty current secret only while that root-owned file says "first", and
// writes the new form ("pin N") over it in the same step, so this can happen exactly once. Then atoll-keyring-rekey
// gives the login keyring the same PIN, and the new secret goes into the lock screen's own prompt: the unlock itself
// is PAM's, as every other one.
//
// A phone that was upgraded rather than installed has no such file, and nothing of this runs.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import St from 'gi://St';

import * as AuthPrompt from 'resource:///org/gnome/shell/gdm/authPrompt.js';
import * as Dialog from 'resource:///org/gnome/shell/ui/dialog.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as ModalDialog from 'resource:///org/gnome/shell/ui/modalDialog.js';

Gio._promisify(Gio.Subprocess.prototype, 'communicate_async', 'communicate_finish');

const FORM_DIR = '/var/lib/atoll/screen-lock';
const HELPER = '/usr/libexec/atoll-set-own-password';
const REKEY = '/usr/libexec/atoll-keyring-rekey';
// what the form file says while the owner has never chosen a secret (image/system.sh writes it, the helper takes it away)
const MARK = 'first';
// the helper's own rule on a new secret, in bytes
const MIN_SECRET = 4;
const MAX_SECRET = 127;

const bytesOf = text => new TextEncoder().encode(text);

// `argv` run with `input` (bytes, NULs and all) on its standard input: {status, stderr}
async function spawnWithInput(argv, input) {
    const process = Gio.Subprocess.new(argv, Gio.SubprocessFlags.STDIN_PIPE | Gio.SubprocessFlags.STDERR_PIPE);
    const [, , stderr] = await process.communicate_async(GLib.Bytes.new(input), null);
    return {status: process.get_exit_status(), stderr: stderr ? new TextDecoder().decode(stderr.toArray()) : ''};
}

// The lock screen's own prompt answered with @secret: the secret goes in character by character, as the PIN pad's keys
// do, so PAM decides this unlock as it decides every other one.
//
// The prompt is built anew first: GNOME Shell Mobile's lock screen reads the form file once, when it builds the prompt,
// and this session built it while the file still said "first" — it would show six dots and submit at the sixth digit,
// which for a PIN of another length is a wrong attempt against the lockout. A new prompt reads "pin N".
//
// false where this shell's lock screen has no such prompt (a shell without Atoll's PIN pad): the owner then types the
// new PIN on it themselves.
function unlockWithSecret(secret) {
    const dialog = Main.screenShield?._dialog;
    if (!dialog?._showPrompt || !dialog._authPrompt?.addCharacter) {
        console.warn('Atoll: the first PIN is set, but this lock screen has no prompt to unlock with it');
        return false;
    }
    if (dialog._maybeDestroyAuthPrompt && dialog._ensureAuthPrompt) {
        dialog._maybeDestroyAuthPrompt();
        dialog._ensureAuthPrompt();
    }
    const prompt = dialog._authPrompt;
    dialog._showPrompt();
    prompt.clear();
    for (const char of secret)
        prompt.addCharacter(char);
    // the lock screen submits a PIN by itself once as many digits are in as the form file names; a password, or a PIN
    // the prompt does not count to, goes now
    if (prompt._entry?.clutter_text?.get_text())
        prompt._entry.clutter_text.activate();
    return true;
}

export class FirstPin {
    // gettext: the extension's. The rest is the system's; a test passes its own. spawn(argv, input) resolves to
    // {status, stderr}; unlock(secret) answers the lock screen with the new secret
    constructor({gettext, formDir = FORM_DIR, user = GLib.get_user_name(), helper = HELPER, rekey = REKEY,
        spawn = spawnWithInput, unlock = unlockWithSecret}) {
        this._ = gettext;
        this._form = Gio.File.new_for_path(GLib.build_filenamev([formDir, user]));
        this._helper = helper;
        this._rekey = rekey;
        this._spawn = spawn;
        this._unlock = unlock;
        this._dialog = null;
        this._shieldId = 0;
        this._chosen = null;
        this._busy = false;
        // whether this phone has a first PIN to ask for at all (a test reads it; nothing else runs without it)
        this.needed = this._marked() && this._canSet();
        if (!this.needed)
            return;
        if (!Main.screenShield) {
            console.error('Atoll: a first PIN to choose, but no lock screen to ask on (no GDM?)');
            return;
        }
        this._shieldId = Main.screenShield.connect('lock-screen-shown', () => this.ask());
        if (Main.screenShield.locked)
            this.ask();
    }

    destroy() {
        if (this._shieldId)
            Main.screenShield.disconnect(this._shieldId);
        this._shieldId = 0;
        this._close();
    }

    // whether the form file is the mark image/system.sh writes: nobody has chosen a secret yet
    _marked() {
        try {
            const [, bytes] = this._form.load_contents(null);
            return new TextDecoder().decode(bytes).trim() === MARK;
        } catch {
            return false;
        }
    }

    // whether there is a helper to set the PIN with. A question nothing can answer would be a phone its owner cannot
    // get into: where atoll-password is not installed (the image does not carry it yet, see image/check-image.sh) the
    // mark is ignored and the lock screen behaves as it does without any of this
    _canSet() {
        if (GLib.file_test(this._helper, GLib.FileTest.IS_EXECUTABLE))
            return true;
        console.error(`Atoll: a first PIN to choose, but no ${this._helper} (atoll-password is not installed): ` +
                      'the lock screen takes the password the image carries');
        return false;
    }

    get dialog() {
        return this._dialog;
    }

    // the entry the PIN is typed into, the PIN pad above it (none on a shell without one), and the dialog's words:
    // a test reads them
    get entry() {
        return this._entry;
    }

    get pad() {
        return this._pad;
    }

    get words() {
        return `${this._content?.title}|${this._content?.description}`;
    }

    // the dialog, unless it is already up or the mark has gone in the meantime (another session set the PIN)
    ask() {
        if (this._dialog || !this.needed || !this._marked())
            return;
        this._dialog = this._build();
        if (!this._dialog.open())
            console.error('Atoll: the dialog for the first PIN did not open: the lock screen takes the image password');
    }

    // The modal dialog is in the shell's modalDialogGroup, which layout.js adds to the uiGroup after the
    // screenShieldGroup and before the on-screen keyboard's: over the lock screen, under the keyboard (measured in
    // gnome-shell 51.2's layout.js, lines 274-302)
    _build() {
        const dialog = new ModalDialog.ModalDialog({styleClass: 'prompt-dialog', destroyOnClose: true});
        this._content = new Dialog.MessageDialogContent();
        dialog.contentLayout.add_child(this._content);

        // St.PasswordEntry, the entry the shell's own prompt uses (authPrompt.js): the dots and the key that shows
        // what was typed come with it
        this._entry = new St.PasswordEntry({style_class: 'prompt-dialog-password-entry', can_focus: true, x_expand: true});
        this._entry.clutter_text.connect('activate', () => this.next());
        dialog.contentLayout.add_child(this._entry);

        // the lock screen's own PIN pad, with its own keys: digits, delete, delete all, and the key that hands over to
        // the full keyboard — here by giving the entry the focus, which is what brings the on-screen keyboard up, so a
        // password of letters is typed instead of a PIN (the helper takes either; the form file then says "password").
        // Only GNOME Shell Mobile has that pad; on a shell without it the entry and the on-screen keyboard are the
        // whole dialog
        if (AuthPrompt.PinUnlockKeyboard) {
            this._pad = new AuthPrompt.PinUnlockKeyboard();
            this._pad.connect('char', (_pad, char) => this._type(char));
            this._pad.connect('delete-last', () => this._entry.set_text(this._entry.get_text().slice(0, -1)));
            this._pad.connect('delete-all', () => this._entry.set_text(''));
            this._pad.connect('show-full-keyboard', () => this._entry.grab_key_focus());
            dialog.contentLayout.add_child(this._pad);
        } else {
            console.log('Atoll: the first PIN is asked without a PIN pad (this shell has none)');
            this._entry.grab_key_focus();
        }

        this._button = dialog.addButton({label: this._('Next'), action: () => this.next(), default: true});
        dialog.connect('closed', () => {
            if (this._dialog === dialog)
                this._dialog = null;
        });
        this._choose();
        return dialog;
    }

    _type(char) {
        const text = this._entry.get_text();
        if (bytesOf(text + char).length <= MAX_SECRET)
            this._entry.set_text(text + char);
    }

    // the dialog back at its first question, with @message (none when empty) under it
    _choose(message = '') {
        this._chosen = null;
        this._entry.set_text('');
        this._content.title = this._('Choose a PIN');
        this._content.description = message ||
            this._('This phone still has the password of the image it was installed from. Choose a PIN of your own: ' +
                   'the lock screen asks for it from now on.');
        this._button.label = this._('Next');
    }

    // the entry's content taken: the PIN once to choose it, once to confirm it, then set. A test calls this for a tap
    // on the button
    next() {
        if (this._busy)
            return;
        const secret = this._entry.get_text();
        const length = bytesOf(secret).length;
        if (length < MIN_SECRET || length > MAX_SECRET) {
            this._entry.set_text('');
            this._content.description = this._('A PIN is at least four digits long.');
            return;
        }
        if (this._chosen === null) {
            this._chosen = secret;
            this._entry.set_text('');
            this._content.title = this._('Repeat the PIN');
            this._content.description = this._('Type the same PIN again.');
            this._button.label = this._('Set PIN');
            return;
        }
        if (secret !== this._chosen) {
            this._choose(this._('The two PINs are not the same. Choose one again.'));
            return;
        }
        this._set(secret).catch(e => {
            this._busy = false;
            console.warn(`Atoll: the first PIN: ${e.message}`);
            this._choose(this._('The PIN could not be set. Choose one again.'));
        });
    }

    // @secret as the account's password (an empty current one: the helper allows it only while the mark is there),
    // then as the login keyring's, then into the lock screen's prompt
    async _set(secret) {
        this._busy = true;
        this._content.description = this._('Setting the PIN…');
        const {status, stderr} = await this._spawn(['pkexec', this._helper], bytesOf(`\0${secret}\0`));
        if (status !== 0) {
            console.warn(`Atoll: the first PIN: ${this._helper} exited ${status}: ${stderr.trim()}`);
            this._busy = false;
            this._choose(this._('The PIN could not be set. Choose one again.'));
            return;
        }
        await this._rekeyKeyring(secret);
        this._close();
        this._unlock(secret);
    }

    // the login keyring, which pam_gnome_keyring unlocks with the account password, gets the same PIN. One that is
    // locked, or not there yet, is no reason to keep the phone locked: it is logged, and the PIN stands
    async _rekeyKeyring(secret) {
        try {
            const {status, stderr} = await this._spawn([this._rekey, '--current-empty'], bytesOf(`${secret}\n\n`));
            if (status !== 0)
                console.warn(`Atoll: the first PIN: ${this._rekey} exited ${status}: ${stderr.trim()}`);
        } catch (e) {
            console.warn(`Atoll: the first PIN: ${this._rekey}: ${e.message}`);
        }
    }

    _close() {
        this._dialog?.close();
        this._dialog = null;
        this._busy = false;
    }
}
