// authflow.js, what the admin prompts do, with stand-ins for polkit's helper sessions, the lock screen, the views and
// the agent's complete(), and the real secret.js on files of the test's own. auth-flow.sh runs it.
//
//   A  a PIN: the prompt (the PIN pad, polkit's message under "Enter PIN"), polkit's helper asked once it asks, the
//      right PIN authorizes: the prompt goes, complete(not dismissed), the count starts again
//   B  a PIN typed before the helper asks is answered when it does
//   C  a wrong PIN: counted, the keys shake, "Wrong PIN", a new session for the next attempt; then the right one
//   D  the lockout is the lock screen's: four wrong left by the lock screen, one more here locks out for 30 s, the
//      prompt counts it down, input off, and nothing goes to polkit meanwhile
//   E  three digits or fewer are no attempt
//   F  Cancel, the back gesture: dismissed, the helper's session cancelled
//   G  polkit's cancel (the program went): the prompt goes, complete(not dismissed)
//   H  Swipe (a package from a file, which polkit still asks for): the password from before Swipe in its form as
//      root keeps it (the PIN pad, the pattern), or a password field without root's record; "Use the ... you had
//      before Swipe" over polkit's message, no auto-confirm, one character an attempt; the right one authorizes and
//      keeps the lock screen's PIN length; no "Needs a screen lock" alert any more
//   I  an identity that is not the phone's user: the "Needs an administrator" alert, no session
//   J  locked when polkit asks: nothing until the unlock; locking with a prompt up puts it away, the unlock brings it
//      back, the request still the same
//   K  the agent off (drop()): dismissed; its current request is what language.js waits for
//   L  the helper asking a second time, or ending without asking: "Could not check", no attempt counted
//   M  the pattern, and auto-confirm from the lock screen's last 6-digit PIN
//   N  root's record of the password's form over lock-type: a PIN while lock-type says pattern, and the other way
//      round (the S20, 12-05: lock-type said PIN over a pattern)
//   O  Settings' SSH switch (org.vibeos.ssh.on, pkexec of vibeos-ssh), as an install: the PIN pad, the pattern, the
//      right one authorizes; with Swipe 45-vibeos-swipe.rules answers and the agent is never asked (auth/tests/
//      swipe-rules.js), and should polkit ask all the same (rules older than the extension) the secret from before
//      Swipe in its form, never a bare password field while root keeps the form (the owner's S10e, 12-05)
//   P  fprintd's enroll action (Settings' Fingerprint, adding or deleting one): Android's confirmation words, "Enter
//      your device PIN" over "Your PIN verifies it's you" (the pattern's for a pattern), never fprintd's message, kept
//      under "Wrong PIN" and after a helper's word; the right one authorizes; with Swipe fprintd's message as any
//      other action's
import GLib from 'gi://GLib';
import System from 'system';

import {AuthFlow} from './authflow.js';
import {OwnerSecret} from './secret.js';

let failures = 0;
function check(name, ok, detail = '') {
    print(`${ok ? 'PASS' : 'FAIL'} ${name}${detail ? ` (${detail})` : ''}`);
    if (!ok)
        failures++;
}

function spin(ms) {
    const loop = new GLib.MainLoop(null, false);
    GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
        loop.quit();
        return GLib.SOURCE_REMOVE;
    });
    loop.run();
}

class Emitter {
    constructor() {
        this._handlers = new Map();
        this._next = 1;
    }

    connect(signal, handler) {
        this._handlers.set(this._next, [signal, handler]);
        return this._next++;
    }

    disconnect(id) {
        this._handlers.delete(id);
    }

    emit(signal, ...args) {
        for (const [s, h] of [...this._handlers.values()]) {
            if (s === signal)
                h(this, ...args);
        }
    }

    get handlers() {
        return this._handlers.size;
    }
}

class Keyguard extends Emitter {
    constructor() {
        super();
        this.showing = false;
    }

    set(showing) {
        this.showing = showing;
        this.emit('changed');
    }
}

// PolkitAgent.Session: what the flow did with it
const sessions = [];
class Session extends Emitter {
    constructor(user, cookie) {
        super();
        this.user = user;
        this.cookie = cookie;
        this.initiated = false;
        this.responses = [];
        this.cancelled = false;
        sessions.push(this);
    }

    initiate() {
        this.initiated = true;
    }

    response(text) {
        this.responses.push(text);
    }

    cancel() {
        this.cancelled = true;
    }
}
const last = () => sessions.at(-1);

// the views: what was asked of them
const views = [];
class View {
    constructor(type, params) {
        Object.assign(this, params);
        this.params = params;
        this.type = type;
        this.showing = false;
        this.shown = 0;
        this.message = null;
        this.enabled = null;
        this.wrongs = 0;
        this.lockouts = [];
        this.destroyed = false;
        this.strings = {prompt: 'Enter PIN', wrong: 'Wrong PIN. Try again.', tooMany: 'Too many',
            beforeSwipe: 'Before Swipe.'};
        views.push(this);
    }

    show() {
        this.showing = true;
        this.shown++;
    }

    hide() {
        this.showing = false;
    }

    setMessage(primary, secondary) {
        this.message = [primary, secondary];
    }

    setEnabled(on) {
        this.enabled = on;
    }

    wrong() {
        this.wrongs++;
    }

    lockout(seconds) {
        this.lockouts.push(seconds);
        this.message = [`Try again in ${seconds}`, this.strings.tooMany];
    }

    disappear(done) {
        this.disappeared = true;
        done();
    }

    destroy() {
        this.destroyed = true;
        this.showing = false;
    }
}
const ui = {
    prompt: params => new View('prompt', params),
    alert: params => new View('alert', params),
};
const view = () => views.at(-1);

const dir = GLib.dir_make_tmp('auth-flow-XXXXXX');
const path = name => GLib.build_filenamev([dir, name]);
const settings = {type: 'pin', get_string() {
    return this.type;
}, connect: () => 1, disconnect() {}};
GLib.file_set_contents(path('group'), 'sudo:x:27:user\nvibeos-swipe:x:990:\n');
// root's record of the password's form (vibeos-set-own-password's /var/lib/vibeos/screen-lock), none at first
GLib.mkdir_with_parents(path('forms'), 0o755);
const form = kind => kind ? GLib.file_set_contents(path('forms/user'), `${kind}\n`) : GLib.unlink(path('forms/user'));

function makeFlow(secret, keyguard = new Keyguard()) {
    const completed = [];
    let changes = 0;
    const flow = new AuthFlow({secret, keyguard, ui, session: (u, c) => new Session(u, c),
        complete: d => completed.push(d), user: 'user', changed: () => changes++});
    return {flow, completed, keyguard, changes: () => changes};
}

const MESSAGE = 'Authentication is required to install software';
const ask = (flow, names = ['user'], id = 'org.freedesktop.packagekit.package-install-untrusted') =>
    flow.initiate(id, MESSAGE, 'package-x-generic', 'cookie-1', names);

function main() {
    const secret = new OwnerSecret({groupFile: path('group'), stateFile: path('keyguard.json'), helpers: [],
        user: 'user', settings, formDir: path('forms')});

    // A
    {
        const {flow, completed, changes} = makeFlow(secret);
        ask(flow);
        const s = last();
        check('A a session for the phone\'s user and polkit\'s cookie', s.initiated && s.user === 'user' &&
            s.cookie === 'cookie-1');
        check('A the PIN pad', view().type === 'prompt' && view().kind === 'pin' && view().showing &&
            view().params.message === MESSAGE);
        check('A polkit\'s message under "Enter PIN"', view().message?.[0] === 'Enter PIN' &&
            view().message?.[1] === MESSAGE && view().enabled === true);
        check('A showing, and said so', flow.showing && changes() === 1);
        check('A current is the request', flow.current?.actionId === 'org.freedesktop.packagekit.package-install-untrusted');
        s.emit('request', 'Password: ', false);
        check('A nothing answered before a PIN is entered', s.responses.length === 0);
        view().submit('1478');
        check('A the PIN goes to the helper', s.responses.join() === '1478');
        check('A input off while it checks', view().enabled === false);
        s.emit('completed', true);
        check('A authorized: the prompt goes', view().disappeared && view().destroyed && !flow.showing);
        check('A complete(not dismissed)', completed.join() === 'false');
        check('A no request left', flow.current === null);
        check('A the helper\'s handlers gone', s.handlers === 0);
        flow.destroy();
    }

    // B
    {
        const {flow, completed} = makeFlow(secret);
        ask(flow);
        const s = last();
        view().submit('1478');
        check('B entered before the helper asks: held', s.responses.length === 0);
        s.emit('request', 'Password: ', false);
        check('B answered once it asks', s.responses.join() === '1478');
        s.emit('completed', true);
        check('B authorized', completed.join() === 'false');
        flow.destroy();
    }

    // C
    {
        const {flow, completed} = makeFlow(secret);
        ask(flow);
        let s = last();
        s.emit('request', 'Password: ', false);
        view().submit('0000');
        s.emit('completed', false);
        check('C a wrong PIN: counted', secret.failures === 1, `${secret.failures}`);
        check('C the keys shake, "Wrong PIN", input back on', view().wrongs === 1 &&
            view().message?.[0] === 'Wrong PIN. Try again.' && view().message?.[1] === MESSAGE && view().enabled);
        check('C a new session for the next attempt', last() !== s && last().initiated && s.handlers === 0);
        s = last();
        s.emit('request', 'Password: ', false);
        view().submit('1478');
        s.emit('completed', true);
        check('C then the right one: authorized, the count starts again', completed.join() === 'false' &&
            secret.failures === 0);
        flow.destroy();
    }

    // D
    {
        [1, 2, 3, 4].forEach(() => secret.failed());   // the lock screen's four
        const {flow, completed} = makeFlow(secret);
        ask(flow);
        let s = last();
        check('D four wrong on the lock screen: no lockout yet', view().enabled === true && !secret.lockedOut);
        s.emit('request', 'Password: ', false);
        view().submit('0000');
        s.emit('completed', false);
        check('D the fifth, here: locked out for 30 s', secret.lockedOut && secret.failures === 5);
        check('D the prompt counts it down, input off', view().lockouts[0] >= 29 && view().enabled === false,
            `${view().lockouts}`);
        s = last();
        s.emit('request', 'Password: ', false);
        view().submit('1478');
        check('D nothing goes to polkit during the lockout', s.responses.length === 0);
        spin(1100);
        check('D a second later: one less', view().lockouts.length >= 2 &&
            view().lockouts.at(-1) < view().lockouts[0], `${view().lockouts}`);
        // the lockout over (as if 30 s had gone): the prompt asks again
        secret.lockedUntil = Date.now() - 1;
        spin(1100);
        check('D the lockout over: the prompt again, input on', view().message?.[0] === 'Enter PIN' &&
            view().enabled === true);
        view().submit('1478');
        s.emit('completed', true);
        check('D then authorized', completed.join() === 'false' && secret.failures === 0);
        flow.destroy();
    }

    // E
    {
        const {flow, completed} = makeFlow(secret);
        ask(flow);
        const s = last();
        s.emit('request', 'Password: ', false);
        view().submit('147');
        check('E three digits: no attempt', s.responses.length === 0 && view().wrongs === 1 &&
            secret.failures === 0 && view().enabled === true);
        flow.back();
        check('E (dismissed by back)', completed.join() === 'true');
        flow.destroy();
    }

    // F
    {
        const {flow, completed, changes} = makeFlow(secret);
        ask(flow);
        const s = last();
        view().cancel();
        check('F Cancel: dismissed', completed.join() === 'true' && view().destroyed);
        check('F the helper\'s session cancelled', s.cancelled && s.handlers === 0);
        check('F not showing, and said so', !flow.showing && changes() === 2);
        ask(flow);
        const v = view();
        flow.back();
        check('F back: dismissed', completed.join() === 'true,true' && v.destroyed);
        flow.destroy();
    }

    // G
    {
        const {flow, completed} = makeFlow(secret);
        ask(flow);
        const s = last();
        flow.cancel();
        check('G polkit cancelled: the prompt goes, complete(not dismissed)', completed.join() === 'false' &&
            view().destroyed && s.cancelled);
        flow.destroy();
    }

    // H
    {
        GLib.file_set_contents(path('group'), 'sudo:x:27:user\nvibeos-swipe:x:990:user\n');
        secret.refresh();
        secret.succeeded('123456', 'pin');
        let {flow, completed} = makeFlow(secret);
        ask(flow);
        let s = last();
        check('H Swipe, no record of the form: a password field, a session', view().type === 'prompt' &&
            view().kind === 'password' && view().swipe === true && s.initiated && !views.some(v => v.type === 'alert'));
        check('H "before Swipe" over polkit\'s message, no auto-confirm',
            view().message?.[1] === `Before Swipe. ${MESSAGE}` && view().autoConfirm === 0);
        s.emit('request', 'Password: ', false);
        view().submit('x');
        check('H one character is an attempt', s.responses.join() === 'x');
        s.emit('completed', false);
        check('H a wrong one: counted, "before Swipe" still said', secret.failures === 1 && view().wrongs === 1 &&
            view().message?.[1] === `Before Swipe. ${MESSAGE}`);
        s = last();
        s.emit('request', 'Password: ', false);
        view().submit('old password');
        s.emit('completed', true);
        check('H the right one authorizes, the count starts again, the lock screen\'s PIN length kept',
            completed.join() === 'false' && secret.failures === 0 && secret.pinLength === 6);
        flow.destroy();

        for (const kind of ['pin', 'pattern']) {
            form(kind);
            ({flow, completed} = makeFlow(secret));
            ask(flow);
            check(`H Swipe, root's record a ${kind}: its ${kind === 'pin' ? 'PIN pad' : 'pattern'}, no auto-confirm`,
                view().kind === kind && view().swipe === true && view().autoConfirm === 0 &&
                view().message?.[1] === `Before Swipe. ${MESSAGE}`);
            flow.destroy();
        }
        form(null);
        GLib.file_set_contents(path('group'), 'sudo:x:27:user\nvibeos-swipe:x:990:\n');
        secret.refresh();
    }

    // I
    {
        const {flow, completed} = makeFlow(secret);
        const before = sessions.length;
        ask(flow, ['root', 'admin']);
        check('I another account: the "Needs an administrator" alert, no session', view().type === 'alert' &&
            view().kind === 'admin' && sessions.length === before);
        view().answer(null);
        check('I dismissed', completed.join() === 'true');
        flow.destroy();
    }

    // J
    {
        const keyguard = new Keyguard();
        keyguard.showing = true;
        const {flow, completed} = makeFlow(secret, keyguard);
        const before = views.length;
        ask(flow);
        check('J locked: nothing on the screen', views.length === before && !flow.showing && flow.current !== null);
        keyguard.set(false);
        check('J unlocked: the prompt', views.length === before + 1 && view().showing);
        const v = view();
        keyguard.set(true);
        check('J locked with it up: put away, the request kept', !v.showing && !v.destroyed && flow.current !== null);
        keyguard.set(false);
        check('J unlocked again: the same prompt back, asking', v.showing && v.shown === 2 &&
            v.message?.[0] === 'Enter PIN');
        last().emit('request', 'Password: ', false);
        v.submit('1478');
        last().emit('completed', true);
        check('J authorized', completed.join() === 'false');
        flow.destroy();
        check('J the lock screen let go', keyguard.handlers === 0);
    }

    // K
    {
        const {flow, completed} = makeFlow(secret);
        ask(flow);
        check('K a request open: what language.js waits for', flow.current !== null);
        flow.drop();
        check('K the agent off: dismissed', completed.join() === 'true' && flow.current === null);
        flow.drop();
        check('K nothing more after', completed.join() === 'true');
        flow.destroy();
    }

    // L
    {
        const {flow, completed} = makeFlow(secret);
        ask(flow);
        let s = last();
        s.emit('request', 'Password: ', false);
        view().submit('1478');
        s.emit('request', 'New password: ', false);
        check('L asked a second time: "Could not check", a new session, nothing counted',
            view().message?.[0] === 'Could not check' && last() !== s && s.cancelled && secret.failures === 0);
        s = last();
        s.emit('completed', false);
        check('L ended without asking: "Could not check", nothing counted', view().message?.[0] === 'Could not check' &&
            secret.failures === 0 && last() !== s);
        check('L the request still open', flow.current !== null && completed.length === 0);
        flow.destroy();
        check('L destroyed: dismissed', completed.join() === 'true');
    }

    // M
    {
        settings.type = 'pattern';
        const {flow} = makeFlow(secret);
        ask(flow);
        check('M the pattern', view().kind === 'pattern' && view().autoConfirm === 0);
        flow.destroy();
        settings.type = 'pin';
        secret.succeeded('123456', 'pin');
        const second = makeFlow(secret);
        ask(second.flow);
        check('M auto-confirm by the lock screen\'s last PIN', view().autoConfirm === 6);
        second.flow.destroy();
    }

    // N
    {
        settings.type = 'pattern';
        form('pin');
        let {flow} = makeFlow(secret);
        ask(flow);
        check('N root says PIN, lock-type pattern: the PIN pad', view().kind === 'pin' && view().swipe === false &&
            view().message?.[1] === MESSAGE);
        flow.destroy();
        settings.type = 'pin';
        form('pattern');
        ({flow} = makeFlow(secret));
        ask(flow);
        check('N root says pattern, lock-type pin: the pattern', view().kind === 'pattern');
        flow.destroy();
        form('nonsense');
        ({flow} = makeFlow(secret));
        ask(flow);
        check('N root\'s record unreadable: lock-type', view().kind === 'pin');
        flow.destroy();
        form(null);
    }

    // O
    {
        const SSH = 'Turning on SSH lets anyone who knows your password log in to this device over the network';
        const askSsh = flow => flow.initiate('org.vibeos.ssh.on', SSH, 'dialog-password', 'cookie-ssh', ['user']);
        for (const [kind, entered] of [['pin', '1478'], ['pattern', '14789']]) {
            settings.type = kind;
            const {flow, completed} = makeFlow(secret);
            askSsh(flow);
            const s = last();
            check(`O SSH on, a ${kind}: the ${kind === 'pin' ? 'PIN pad' : 'pattern'}, SSH's message under it`,
                view().type === 'prompt' && view().kind === kind && view().swipe === false &&
                view().message?.[1] === SSH && s.initiated && s.cookie === 'cookie-ssh');
            s.emit('request', 'Password: ', false);
            view().submit(entered);
            s.emit('completed', true);
            check(`O SSH on, a ${kind}: the right one authorizes`, s.responses.join() === entered &&
                completed.join() === 'false' && flow.current === null);
            flow.destroy();
        }
        settings.type = 'pin';
        GLib.file_set_contents(path('group'), 'sudo:x:27:user\nvibeos-swipe:x:990:user\n');
        secret.refresh();
        for (const kind of ['pin', 'pattern']) {
            form(kind);
            const {flow} = makeFlow(secret);
            askSsh(flow);
            check(`O SSH on, Swipe from a ${kind}, polkit asking all the same: the ${kind} from before Swipe`,
                view().kind === kind && view().swipe === true && view().message?.[1] === `Before Swipe. ${SSH}`);
            flow.destroy();
        }
        form(null);
        GLib.file_set_contents(path('group'), 'sudo:x:27:user\nvibeos-swipe:x:990:\n');
        secret.refresh();
    }

    // P
    {
        const FP = 'Privileges are required to enroll or delete fingerprints.';
        const askFp = flow => flow.initiate('net.reactivated.fprint.device.enroll', FP, 'fprint', 'cookie-fp', ['user']);
        const WORDS = {pin: ['Enter your device PIN', "Your PIN verifies it's you"],
            pattern: ['Enter your device pattern', "Your pattern verifies it's you"]};
        for (const [kind, entered] of [['pin', '1478'], ['pattern', '14789']]) {
            settings.type = kind;
            const {flow, completed} = makeFlow(secret);
            askFp(flow);
            let s = last();
            check(`P fingerprint, a ${kind}: Android's words, not fprintd's`, view().type === 'prompt' &&
                view().kind === kind && view().message?.join('|') === WORDS[kind].join('|') && view().enabled,
                JSON.stringify(view().message));
            s.emit('request', 'Password: ', false);
            view().submit(kind === 'pin' ? '0000' : '1235');
            s.emit('completed', false);
            check(`P fingerprint, a ${kind}: a wrong one, Android's words still under it`,
                view().message?.[0] === 'Wrong PIN. Try again.' && view().message?.[1] === WORDS[kind][1],
                JSON.stringify(view().message));
            s = last();
            s.emit('show-info', 'Fingerprint reader busy');
            check(`P fingerprint, a ${kind}: a helper's word under Android's header`,
                view().message?.join('|') === `${WORDS[kind][0]}|Fingerprint reader busy`);
            s.emit('request', 'Password: ', false);
            view().submit(entered);
            s.emit('completed', true);
            check(`P fingerprint, a ${kind}: the right one authorizes`, s.responses.join() === entered &&
                completed.join() === 'false' && flow.current === null);
            flow.destroy();
        }
        settings.type = 'pin';
        // any other action, the same moment: polkit's message
        {
            const {flow} = makeFlow(secret);
            ask(flow);
            check('P another action: polkit\'s message under "Enter PIN"', view().message?.join('|') ===
                `Enter PIN|${MESSAGE}`);
            flow.destroy();
        }
        GLib.file_set_contents(path('group'), 'sudo:x:27:user\nvibeos-swipe:x:990:user\n');
        secret.refresh();
        form('pin');
        {
            const {flow} = makeFlow(secret);
            askFp(flow);
            check('P fingerprint with Swipe: the PIN from before Swipe, fprintd\'s message', view().swipe === true &&
                view().message?.join('|') === `Enter PIN|Before Swipe. ${FP}`, JSON.stringify(view().message));
            flow.destroy();
        }
        form(null);
        GLib.file_set_contents(path('group'), 'sudo:x:27:user\nvibeos-swipe:x:990:\n');
        secret.refresh();
    }
    secret.destroy();
}

try {
    main();
} catch (e) {
    logError(e);
    failures++;
}
spin(200);
GLib.spawn_command_line_sync(`rm -rf ${dir}`);
print(failures ? `${failures} FAILED` : 'ALL PASSED');
System.exit(failures ? 1 : 0);
