// first-pin.sh's automation script, inside GNOME Shell started with --mode=atoll. shell@atoll's own part reads the
// real /var/lib/atoll/screen-lock; the script makes the part itself, with a form directory of its own, a spawn that
// records the command and its input instead of running pkexec, and a stand-in for the unlock:
//   A  no form file, or one that names a form already: nothing to ask, no dialog
//   B  the mark "first": the dialog asks for a PIN, and a second ask() opens no second one
//   C  fewer than four digits: refused, the dialog still asks
//   D  two PINs that differ: back to the first question, nothing run
//   E  the same PIN twice: pkexec HELPER with an empty current secret and the new one, then the keyring, then the
//      unlock with the new PIN, and the dialog is gone
//   F  a helper that fails: the dialog stays and asks again, and nothing is unlocked
//   G  the mark taken away in the meantime (another session set the PIN): no dialog
//   H  the mark, but no atoll-set-own-password to answer it with: nothing to ask (a question nothing can answer
//      would be a phone its owner cannot get into)
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as ModalDialog from 'resource:///org/gnome/shell/ui/modalDialog.js';
import {ExtensionState} from 'resource:///org/gnome/shell/misc/extensionUtils.js';

const say = (...a) => console.log(['TEST', ...a].join(' '));
let failures = 0;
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
// a form directory with the file for user "user" as @content, or none at all
function forms(content) {
    const dir = GLib.dir_make_tmp('screen-lock-XXXXXX');
    if (content !== null)
        GLib.file_set_contents(`${dir}/user`, content);
    return dir;
}
const read = dir => {
    const [ok, bytes] = GLib.file_get_contents(`${dir}/user`);
    return ok ? new TextDecoder().decode(bytes) : null;
};

let started = false;
export function init() {
    if (!Main.layoutManager._startingUp) {
        GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
            run().catch(e => {
                logError(e);
                Meta.exit(Meta.ExitCode.ERROR);
            });
            return GLib.SOURCE_REMOVE;
        });
    }
    GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, 300, () => {
        if (!started) {
            say('FAIL', 'the startup never completed');
            Meta.exit(Meta.ExitCode.ERROR);
        }
        return GLib.SOURCE_REMOVE;
    });
}

export async function run() {
    if (started)
        return;
    started = true;
    // the dialog needs a grab, which the lock screen holds: the test asks on the unlocked session, and the part is
    // made by hand. That the lock screen is behind the modal is not checked here (a phone measurement)
    Main.screenShield.deactivate(false);
    await until(() => !Main.screenShield.locked && Main.sessionMode.currentMode === 'atoll', 30000);
    const atoll = Main.extensionManager.lookup('shell@atoll');
    await until(() => atoll?.state === ExtensionState.ACTIVE && atoll.stateObj?._started, 30000);
    check('shell@atoll runs', atoll?.stateObj?._started === true);
    check('the firstpin part is among its parts', atoll?.stateObj?._running?.includes('firstpin'),
        JSON.stringify(atoll?.stateObj?._running));

    const {FirstPin} = await import(`${atoll.dir.get_uri()}/firstpin.js`);
    const gettext = s => s;
    // the part asks nothing where the helper is not installed, so a file to find in its place (never run: the spawn
    // below stands in for pkexec)
    const bin = GLib.dir_make_tmp('libexec-XXXXXX');
    const helper = `${bin}/atoll-set-own-password`;
    GLib.file_set_contents(helper, '');
    Gio.File.new_for_path(helper).set_attribute_uint32('unix::mode', 0o755, Gio.FileQueryInfoFlags.NONE, null);
    const rekey = '/usr/libexec/atoll-keyring-rekey';
    let calls = [];
    let unlocked = [];
    let result = {status: 0, stderr: ''};
    const spawn = async (argv, input) => {
        // the NULs the helper reads its two secrets between are shown as | here
        calls.push(`${argv.join(' ')} <${new TextDecoder().decode(input).replace(/\0/g, '|')}`);
        return argv[0] === rekey ? {status: 0, stderr: ''} : result;
    };
    const make = formDir => new FirstPin({gettext, formDir, user: 'user', helper, rekey, spawn,
        unlock: secret => {
            unlocked.push(secret);
            return true;
        }});
    const type = (part, text) => part.entry.set_text(text);

    const none = make(forms(null));
    check('A: no form file: nothing to ask', none.needed === false);
    none.ask();
    check('A: and no dialog', none.dialog === null);
    none.destroy();
    const chosen = make(forms('pin 6\n'));
    check('A: a form file saying "pin 6": nothing to ask', chosen.needed === false);
    chosen.ask();
    check('A: and no dialog', chosen.dialog === null);
    chosen.destroy();

    const dir = forms('first\n');
    const part = make(dir);
    check('B: the mark: a first PIN to ask for', part.needed === true);
    part.ask();
    await until(() => part.dialog, 5000);
    check('B: the dialog is open', part.dialog !== null &&
        [ModalDialog.State.OPENED, ModalDialog.State.OPENING].includes(part.dialog.state), `state ${part.dialog?.state}`);
    check('B: it asks for a PIN', part.words.startsWith('Choose a PIN|'), part.words);
    const first = part.dialog;
    part.ask();
    check('B: a second ask opens no second dialog', part.dialog === first);

    type(part, '123');
    part.next();
    check('C: three digits: refused, still asking', part.words === 'Choose a PIN|A PIN is at least four digits long.' &&
        part.entry.get_text() === '' && calls.length === 0, `${part.words} / ${calls.join(';')}`);

    type(part, '1357');
    part.next();
    check('D: the first PIN taken: it asks for it again', part.words.startsWith('Repeat the PIN|'), part.words);
    type(part, '2468');
    part.next();
    check('D: a different second one: back to the first question',
        part.words === 'Choose a PIN|The two PINs are not the same. Choose one again.' && calls.length === 0,
        `${part.words} / ${calls.join(';')}`);

    type(part, '1357');
    part.next();
    type(part, '1357');
    part.next();
    await until(() => unlocked.length >= 1, 5000);
    check('E: the helper is run with no current secret and the new PIN',
        calls[0] === `pkexec ${helper} <|1357|`, calls.join(';'));
    check('E: then the login keyring gets the same PIN', calls[1] === `${rekey} --current-empty <1357\n\n`,
        calls.join(';'));
    check('E: then the lock screen is answered with it', unlocked.join(',') === '1357', unlocked.join(','));
    check('E: and the dialog is gone', await until(() => part.dialog === null, 5000), `${part.dialog}`);
    // the real helper replaces the mark as it sets the secret (tests/password.sh); here the file is untouched, so the
    // part must not ask again on its own
    check('E: the form file is the helper\'s business, not this part\'s', read(dir) === 'first\n', `${read(dir)}`);
    part.destroy();

    calls = [];
    unlocked = [];
    result = {status: 1, stderr: 'the current PIN is wrong'};
    const failing = make(forms('first\n'));
    failing.ask();
    await until(() => failing.dialog, 5000);
    type(failing, '9753');
    failing.next();
    type(failing, '9753');
    failing.next();
    await until(() => calls.length >= 1, 5000);
    await sleep(300);
    check('F: a helper that fails: the dialog stays and asks again',
        failing.dialog !== null && failing.words === 'Choose a PIN|The PIN could not be set. Choose one again.',
        `${failing.dialog} / ${failing.words}`);
    check('F: nothing is unlocked, and the keyring is left alone', unlocked.length === 0 && calls.length === 1,
        `${unlocked.join(',')} / ${calls.join(';')}`);
    failing.destroy();

    const gone = forms('first\n');
    const late = make(gone);
    GLib.file_set_contents(`${gone}/user`, 'pin 4\n');
    late.ask();
    await sleep(300);
    check('G: the mark taken away in the meantime: no dialog', late.dialog === null, `${late.dialog}`);
    late.destroy();

    const helperless = new FirstPin({gettext, formDir: forms('first\n'), user: 'user',
        helper: `${bin}/not-installed`, rekey, spawn, unlock: () => true});
    check('H: the mark, but no helper to answer it with: nothing to ask', helperless.needed === false);
    helperless.ask();
    await sleep(300);
    check('H: and no dialog', helperless.dialog === null, `${helperless.dialog}`);
    helperless.destroy();

    say(failures ? `${failures} FAILED` : 'ALL PASSED');
    Meta.exit(failures ? Meta.ExitCode.ERROR : Meta.ExitCode.SUCCESS);
}
