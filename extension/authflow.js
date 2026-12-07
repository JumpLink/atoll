// What the shell's admin prompts do (authprompt.js has polkit's agent and what they look like; this has nothing of GNOME
// Shell's, so a test drives it with stand-ins: tests/auth-flow.js).
//
// polkitd asks the agent to authenticate one of the identities it names for an action: the phone's own user, an
// administrator (in sudo), whose password is the PIN or the pattern. What the agent does:
//   - with a PIN or pattern: asks for it as the lock screen does, the PIN pad or the pattern grid (the action's message
//     under the prompt, Cancel below), and answers polkit's helper (PolkitAgent.Session: the PAM conversation of
//     polkit-agent-helper-1) with it. A wrong one counts with the lock screen's (secret.js), so the lockout is the same
//     one, here and there.
//   - with Swipe: polkit asks only for what 45-vibeos-swipe.rules does not allow without a secret (a package from a
//     file, a disk, a firmware, ...), and that needs the password, which Swipe kept: it is asked for in the form it
//     has as root keeps it (secret.js formBeforeSwipe), the PIN pad or the pattern, "the one you had before Swipe",
//     or in a password field where root has no record of its form (a password from before that record). Never an
//     alert that sends the owner off to set a screen lock (owner, 12-05). The lock screen's count of wrong attempts
//     counts these too.
//   - for an identity that is not the phone's user (polkit asks for another account's password): an alert that it
//     cannot be asked here. Never a password text field.
// While the phone is locked the request waits, as GNOME's own agent has it, and comes up once it is unlocked; locking
// with a prompt up puts it away until then. Cancel, the back gesture and Escape dismiss it.
import GLib from 'gi://GLib';

import {_, N_} from './l10n.js';
import {MIN_AUTO_CONFIRM} from './secret.js';

// a secret shorter than this is no attempt (the lock screen's rule: 3 characters or fewer)
const MIN_ATTEMPT = 4;

// Android's own words where Android has a screen of its own for the step, in place of polkit's message: adding or
// deleting a fingerprint (fprintd's enroll action, which Settings' Fingerprint asks for before its first page) asks as
// Android's Settings confirms the screen lock before Fingerprint (ConfirmLockPassword, ConfirmLockPattern: their header
// and their details), not with fprintd's "Authentication is required to enroll ...". Every other action keeps polkit's
// message, and so does this one with Swipe, whose prompt says first which secret it wants.
const ANDROID_WORDS = {
    'net.reactivated.fprint.device.enroll': {
        // android: Settings lockpassword_confirm_your_pin_header, lockpassword_confirm_your_pin_generic
        pin: [N_('Enter your device PIN'), N_("Your PIN verifies it's you")],
        // android: Settings lockpassword_confirm_your_pattern_header, lockpassword_confirm_your_pattern_generic
        pattern: [N_('Enter your device pattern'), N_("Your pattern verifies it's you")],
    },
};

export class AuthFlow {
    // secret: the OwnerSecret (secret.js); keyguard: {showing, connect('changed', fn) -> id, disconnect(id)};
    // ui: {prompt(params) -> view, alert(params) -> alert} (authprompt.js's, or the test's); session(user, cookie):
    // a new PolkitAgent.Session-like {initiate(), response(text), cancel(), connect(signal, fn) -> id, disconnect(id)};
    // complete(dismissed): the agent's; user: the session's user name; changed(): the prompt showed or went
    constructor({secret, keyguard, ui, session, complete, user = GLib.get_user_name(), changed = () => {}}) {
        this._secret = secret;
        this._keyguard = keyguard;
        this._ui = ui;
        this._newSession = session;
        this._complete = complete;
        this._user = user;
        this._changed = changed;
        this._request = null;
        this._keyguardId = keyguard?.connect('changed', () => this._sync()) ?? 0;
    }

    // the request polkit has given the agent, until it is done (also while it waits behind the lock screen)
    get current() {
        return this._request;
    }

    // a prompt or an alert on the screen
    get showing() {
        return !!this._request?.view?.showing;
    }

    // polkit's 'initiate'
    initiate(actionId, message, iconName, cookie, userNames) {
        if (this._request) {
            // the agent takes one at a time (shell-polkit-authentication-agent.c), the next only once the last is
            // complete: one still open here is stale, and goes without a word to polkit, which has the new one now
            log(`vibeos: polkit gave the agent ${actionId} with ${this._request.actionId} still open`);
            this._finish(true, false);
        }
        const mode = !userNames.includes(this._user) ? 'admin' : 'prompt';
        // with Swipe the password the phone had before it, in its form as root keeps it
        const swipe = !this._secret.secure;
        const kind = swipe ? this._secret.formBeforeSwipe : this._secret.kind;
        const words = !swipe && mode === 'prompt' ? ANDROID_WORDS[actionId]?.[kind] : null;
        this._request = {actionId, message: words ? _(words[1]) : message, header: words ? _(words[0]) : null, cookie,
            mode, kind, swipe, view: null, session: null, ids: [], asked: false, answer: null, responded: false,
            checking: false, countdownId: 0};
        console.log(`vibeos: polkit asks for ${actionId}: ${mode === 'prompt'
            ? `the ${kind}${swipe ? ' from before Swipe' : ''}` : `another account (${userNames})`}`);
        if (mode === 'prompt')
            this._startSession();
        this._sync();
    }

    // polkit's 'cancel': the program that asked went, or polkitd gave up
    cancel() {
        if (this._request)
            console.log(`vibeos: polkit cancelled ${this._request.actionId}`);
        this._finish(false);
    }

    // the back gesture, Escape
    back() {
        if (this.showing)
            this._dismiss();
    }

    // shown while unlocked, put away while locked
    _sync() {
        const r = this._request;
        if (!r)
            return;
        if (this._keyguard?.showing) {
            if (r.view?.showing) {
                r.view.hide();
                this._stopCountdown();
                this._changed();
            }
            return;
        }
        if (!r.view)
            r.view = this._makeView(r);
        if (!r.view.showing) {
            r.view.show();
            if (r.mode === 'prompt')
                this._prompt();
            this._changed();
        }
    }

    _makeView(r) {
        if (r.mode !== 'prompt') {
            return this._ui.alert({kind: r.mode, message: r.message,
                answer: () => this._dismiss()});
        }
        return this._ui.prompt({kind: r.kind, swipe: r.swipe, message: r.message, autoConfirm: this._autoConfirm(r),
            submit: secret => this._submit(secret), cancel: () => this._dismiss()});
    }

    // auto-confirm as on the lock screen: a PIN of 6 digits or more goes as its last digit is typed. Not for the PIN
    // from before Swipe: the length kept is the lock screen's last, from before then too, or none
    _autoConfirm(r) {
        const length = this._secret.pinLength;
        return r.kind === 'pin' && !r.swipe && length >= MIN_AUTO_CONFIRM ? length : 0;
    }

    // the prompt: "Enter PIN", "Draw pattern", or Android's own header for the action (ANDROID_WORDS)
    _header(r) {
        return r.header ?? r.view.strings.prompt;
    }

    // under the prompt: polkit's message (or Android's for the action), and with Swipe first which secret it is ("the
    // PIN you had before Swipe")
    _below(r) {
        return r.swipe ? `${r.view.strings.beforeSwipe} ${r.message}` : r.message;
    }

    // the prompt as it is now: asking, or counting a lockout down
    _prompt() {
        const r = this._request;
        if (!r?.view)
            return;
        if (this._secret.lockedOut) {
            this._startCountdown();
            return;
        }
        r.view.setMessage(this._header(r), this._below(r));
        r.view.setEnabled(true);
    }

    _startCountdown() {
        const r = this._request;
        this._stopCountdown();
        r.view.setEnabled(false);
        const tick = () => {
            const left = this._secret.secondsLeft;
            if (this._request !== r || !r.view?.showing) {
                r.countdownId = 0;
                return GLib.SOURCE_REMOVE;
            }
            if (left <= 0) {
                r.countdownId = 0;
                r.view.setMessage(this._header(r), this._below(r));
                r.view.setEnabled(true);
                return GLib.SOURCE_REMOVE;
            }
            r.view.lockout(left);
            return GLib.SOURCE_CONTINUE;
        };
        tick();
        if (this._secret.lockedOut)
            r.countdownId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 1000, tick);
    }

    _stopCountdown() {
        const r = this._request;
        if (r?.countdownId)
            GLib.source_remove(r.countdownId);
        if (r)
            r.countdownId = 0;
    }

    // --- polkit's helper

    _startSession() {
        const r = this._request;
        this._endSession();
        r.session = this._newSession(this._user, r.cookie);
        r.asked = false;
        r.responded = false;
        r.ids = [
            r.session.connect('request', (_s, request, echoOn) => this._asked(request, echoOn)),
            r.session.connect('completed', (_s, gained) => this._completed(gained)),
            r.session.connect('show-error', (_s, text) => this._shown(text)),
            r.session.connect('show-info', (_s, text) => this._shown(text)),
        ];
        r.session.initiate();
    }

    _endSession(completed = false) {
        const r = this._request;
        if (!r?.session)
            return;
        r.ids.forEach(id => r.session.disconnect(id));
        r.ids = [];
        if (!completed)
            r.session.cancel();
        r.session = null;
    }

    _asked(request, echoOn) {
        const r = this._request;
        if (r.responded) {
            // PAM asks a second thing (a new password for an expired one): nothing the PIN pad can answer
            log(`vibeos: polkit's helper asks again (${request}): not answered`);
            this._couldNotCheck();
            return;
        }
        if (echoOn)
            log(`vibeos: polkit's helper asks for something shown (${request}): answered with the secret`);
        r.asked = true;
        if (r.answer !== null)
            this._respond();
    }

    _respond() {
        const r = this._request;
        r.asked = false;
        r.responded = true;
        r.session.response(r.answer);
    }

    _shown(text) {
        const r = this._request;
        log(`vibeos: polkit's helper says: ${text}`);
        if (r?.view?.showing && text)
            r.view.setMessage(this._header(r), text);
    }

    _completed(gained) {
        const r = this._request;
        const responded = r.responded, secret = r.answer;
        this._endSession(true);
        r.answer = null;
        r.checking = false;
        if (gained) {
            if (responded)
                this._secret.succeeded(secret, r.swipe ? null : r.kind);
            console.log(`vibeos: ${r.actionId} authorized`);
            const done = () => this._finish(false);
            if (r.view?.showing)
                r.view.disappear(done);
            else
                done();
            return;
        }
        if (!responded) {
            // the helper ended without asking (PAM could not run): no attempt
            this._couldNotCheck();
            return;
        }
        const timeout = this._secret.failed();
        console.log(`vibeos: wrong ${r.kind} for ${r.actionId} (${this._secret.failures} in a row)`);
        this._startSession();
        if (!r.view?.showing)
            return;
        r.view.wrong();
        if (timeout) {
            this._startCountdown();
        } else {
            r.view.setMessage(r.view.strings.wrong, this._below(r));
            r.view.setEnabled(true);
        }
    }

    _couldNotCheck() {
        const r = this._request;
        r.answer = null;
        r.checking = false;
        this._startSession();
        if (!r.view?.showing)
            return;
        r.view.setMessage(_('Could not check'), _('Try again'));
        r.view.wrong();
        r.view.setEnabled(true);
    }

    // @secret: what was entered, or null for any input (the message goes back to the prompt)
    _submit(secret) {
        const r = this._request;
        if (!r?.view)
            return;
        if (secret === null) {
            if (!this._secret.lockedOut && !r.checking)
                r.view.setMessage(this._header(r), this._below(r));
            return;
        }
        if (this._secret.lockedOut || r.checking) {
            r.view.setEnabled(false);
            return;
        }
        // a password may be short; a PIN or pattern of three or fewer is no attempt, as on the lock screen
        if (secret.length < (r.kind === 'password' ? 1 : MIN_ATTEMPT)) {
            r.view.wrong();
            r.view.setEnabled(true);
            return;
        }
        r.checking = true;
        r.answer = secret;
        r.view.setEnabled(false);
        if (!r.session)
            this._startSession();
        if (r.asked)
            this._respond();
    }

    // Cancel, back, Escape, an alert answered
    _dismiss() {
        if (this._request)
            console.log(`vibeos: ${this._request.actionId} dismissed`);
        this._finish(true);
    }

    // the request done: polkit told (@answer) that it was dismissed, or that it is over (authorized, or cancelled)
    _finish(dismissed, answer = true) {
        const r = this._request;
        if (!r)
            return;
        this._stopCountdown();
        this._endSession();
        r.answer = null;
        this._request = null;
        const shown = !!r.view?.showing;
        r.view?.destroy();
        if (shown)
            this._changed();
        if (answer)
            this._complete(dismissed);
    }

    // the agent going off (unregistered): its request dismissed first
    drop() {
        if (this._request)
            console.log(`vibeos: ${this._request.actionId} dismissed, the agent goes off`);
        this._finish(true);
    }

    // the agent gone
    destroy() {
        this._finish(true);
        if (this._keyguardId)
            this._keyguard.disconnect(this._keyguardId);
        this._keyguardId = 0;
    }
}
