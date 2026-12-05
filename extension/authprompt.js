// The shell's polkit agent, in place of GNOME Shell's (components/polkitAgent.js, whose dialog asks for a password in a
// text field): every admin prompt in the session (Software's install and uninstall through App Installer and
// PackageKit, Settings' own, any other program's) asks as the lock screen does. A PIN on the lock screen's PIN pad, a
// pattern on its grid, over the screen blurred and shaded as the lock screen's bouncer is, the action's message under
// the prompt and Cancel below. With Swipe, polkit asks for nothing it allows without a secret (45-vibeos-swipe.rules),
// and the rest asks for the password the phone had before Swipe, in its form (the PIN pad, the pattern, or a password
// field where root has no record of it), never sending the owner off to set a screen lock. What it does is
// authflow.js's; the secret and the count of wrong attempts are the lock screen's own (secret.js). A terminal's pkexec
// or sudo is not this agent's (polkit's text agent and sudo's own prompt, as before).
//
// The agent goes in place of the shell's in the shell's ComponentManager (Main.componentManager._allComponents
// .polkitAgent), so the session mode turns it on and off as it did the shell's, and anything that looks for the agent
// there finds this one; the shell's comes back when the extension is turned off.
//
// The prompt sits in modalDialogGroup, under the lock screen (which comes over it as the phone locks: the request then
// waits until the unlock), over the windows and under the status bar. On a phone it is upright, as the lock screen's
// bouncer is (rotation.js holds the panel upright while it shows); a tablet's lays out as its bouncer does, either way.
import Clutter from 'gi://Clutter';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
import Polkit from 'gi://Polkit';
import PolkitAgent from 'gi://PolkitAgent';
import Shell from 'gi://Shell';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as Signals from 'resource:///org/gnome/shell/misc/signals.js';

import {AuthFlow} from './authflow.js';
import {belowKeys, PasswordView, PatternView, PinView, Strings, tryAgainIn} from './bouncer.js';
import {_, N_} from './l10n.js';
import {animate, LINEAR} from './motion.js';
import {Dialog} from './pairdialog.js';
import {Color, rgba, SHADE_PANEL} from './palette.js';
import {wholeFrames} from './redraws.js';
import {overWindows} from './scanout.js';
import {AndroidText} from './text.js';
import {geometry, HEIGHT, px, TABLET, WIDTH} from './units.js';

// the lock screen's bouncer backdrop (keyguard.js): the screen blurred this much under the shade panel's tint; a
// tablet's the tint alone, opaque
const BLUR_MAX = 102;
const FADE_MS = 200;
const CANCEL_PAD = [48, 24];        // the Cancel button's padding around its word, px of the reference
// an agent that did not register tries again this many seconds later: after the 1st, 2nd, ... failure, the last for
// every one after that
const REGISTER_RETRY_S = [1, 2, 5, 10, 30];

// with Swipe, under the prompt and before polkit's message: which secret it is, the one the password still is
const BEFORE_SWIPE = {
    /* TRANSLATORS: an admin prompt (a package from a file, ...) with the screen lock on Swipe, under "Enter PIN" */
    pin: N_('Use the PIN you had before Swipe.'),
    /* TRANSLATORS: as above, under "Draw pattern" */
    pattern: N_('Use the pattern you had before Swipe.'),
    /* TRANSLATORS: as above, under "Enter password", where the phone does not know which it was */
    password: N_('Use the PIN or password you had before Swipe.'),
};

// One prompt on the screen: the lock screen's bouncer for @kind ('pin', 'pattern'), or a password field ('password',
// with Swipe only), @message under its prompt
class PromptView {
    constructor({kind, message, autoConfirm, submit, cancel}) {
        this.strings = Object.fromEntries(Object.entries(Strings[kind]).map(([k, v]) => [k, _(v)]));
        this.strings.beforeSwipe = _(BEFORE_SWIPE[kind]);
        this._cancel = cancel;
        this._grab = null;
        this._fade = null;
        this.layer = new St.Widget({name: 'vibeosAuthPrompt', reactive: true, visible: false});
        this._blurLayer = new St.Widget();
        this._blur = new Shell.BlurEffect({mode: Shell.BlurMode.BACKGROUND, radius: BLUR_MAX, brightness: 1});
        this._blurLayer.add_effect(this._blur);
        this._blurLayer.visible = !TABLET;
        this.layer.add_child(this._blurLayer);
        const flat = SHADE_PANEL[0].map(v => Math.round(v * SHADE_PANEL[1]));
        this._scrim = new St.Widget({style: TABLET ? `background-color: rgb(${flat.join(', ')});`
            : `background-color: ${rgba(SHADE_PANEL[0].map(Math.round), SHADE_PANEL[1])};`});
        this.layer.add_child(this._scrim);
        this._view = kind === 'pattern' ? new PatternView({messageLines: 3})
            : kind === 'password' ? new PasswordView({messageLines: 3}) : new PinView({messageLines: 3});
        this._view.autoConfirm = autoConfirm;
        this._view.connect('submit', (_v, secret) => submit(secret));
        this.layer.add_child(this._view);
        // Cancel, under the keys
        this._cancelText = new AndroidText(_('Cancel'), 16, 600, {colour: Color.onSurface});
        this._cancelButton = new St.Button({reactive: true, can_focus: true, accessible_name: _('Cancel'),
            child: this._cancelText, style: `padding: ${px(CANCEL_PAD[1])}px ${px(CANCEL_PAD[0])}px; ` +
                `border-radius: ${px(60)}px;`});
        this._cancelButton.connect('clicked', () => this._cancel());
        this.layer.add_child(this._cancelButton);
        this.layer.connect('key-press-event', (_a, event) => {
            if (event.get_key_symbol() !== Clutter.KEY_Escape)
                return Clutter.EVENT_PROPAGATE;
            this._cancel();
            return Clutter.EVENT_STOP;
        });
        Main.layoutManager.modalDialogGroup.add_child(this.layer);
        overWindows(this.layer);
        geometry.connectObject('changed', () => this._layout(), this);
        this._layout();
    }

    _layout() {
        const monitor = Main.layoutManager.primaryMonitor;
        if (!monitor)
            return;
        this.layer.set_position(monitor.x, monitor.y);
        this.layer.set_size(monitor.width, monitor.height);
        for (const layer of [this._blurLayer, this._scrim])
            layer.set_size(monitor.width, monitor.height);
        this._view.relayout();
        const {x, y} = belowKeys();
        const [, w] = this._cancelButton.get_preferred_width(-1);
        const [, h] = this._cancelButton.get_preferred_height(w);
        this._cancelButton.set_position(Math.round(px(Math.min(x, WIDTH)) - w / 2),
            Math.round(px(Math.min(y, HEIGHT)) - h / 2));
    }

    get showing() {
        return this.layer.visible;
    }

    show() {
        if (this.layer.visible)
            return;
        this._layout();
        this.layer.opacity = 0;
        this.layer.show();
        wholeFrames(this, !TABLET);
        this._grab = Main.pushModal(this.layer, {actionMode: Shell.ActionMode.SYSTEM_MODAL});
        global.stage.set_key_focus(this.layer);
        this._view.appear();
        this._fade?.stop();
        this._fade = animate(this.layer, {from: 0, to: 255, duration: FADE_MS, interpolator: LINEAR,
            onUpdate: v => (this.layer.opacity = Math.round(v)), onDone: () => (this._fade = null)});
    }

    // off the screen for now (the phone locked), the request still open
    hide() {
        if (!this.layer.visible)
            return;
        this._fade?.stop();
        this._fade = null;
        this.layer.hide();
        this._view.park();
        wholeFrames(this, false);
        if (this._grab)
            Main.popModal(this._grab);
        this._grab = null;
    }

    setMessage(primary, secondary) {
        this._view.setMessage(primary, secondary);
    }

    // the keys on or off; Cancel stays
    setEnabled(on) {
        this._view.setEnabled(on);
    }

    wrong() {
        this._view.wrong();
    }

    lockout(seconds) {
        this._view.setMessage(tryAgainIn(seconds), this.strings.tooMany);
    }

    // the right secret: the bouncer's own going, then the whole prompt
    disappear(onDone) {
        this._view.disappear(() => {
            this._fade?.stop();
            this._fade = animate(this.layer, {from: 255, to: 0, duration: FADE_MS, interpolator: LINEAR,
                onUpdate: v => (this.layer.opacity = Math.round(v)), onDone: () => {
                    this._fade = null;
                    onDone();
                }});
        });
    }

    destroy() {
        this.hide();
        geometry.disconnectObject(this);
        this.layer.destroy();
    }
}

// An alert in place of a prompt (pairdialog.js's dialog): @kind 'admin' (another account's password)
class AlertView {
    constructor({kind, message, answer}) {
        this._dialog = new Dialog({kind, message}, value => answer(value));
        this.layer = this._dialog.layer;
    }

    get showing() {
        return this._dialog.showing;
    }

    show() {
        this._dialog.show();
    }

    hide() {
        this._dialog.hide();
    }

    destroy() {
        this._dialog.close();
    }
}

// the views AuthFlow shows (tests/auth-prompt.js draws them too)
export const ui = {
    prompt: params => new PromptView(params),
    alert: params => new AlertView(params),
};

function newSession(user, cookie) {
    return new PolkitAgent.Session({identity: Polkit.UnixUser.new_for_name(user), cookie});
}

// polkit's agent for the session (Shell.PolkitAuthenticationAgent: one request at a time, the rest queued)
const LockAuthAgent = GObject.registerClass(
class LockAuthAgent extends Shell.PolkitAuthenticationAgent {
    // flow: AuthFlow's parameters but `complete`, which is this agent's; freePath: called before each register() after
    // a failure
    constructor(flow, freePath = () => {}) {
        super();
        this._registered = false;
        this._freePath = freePath;
        this._retryId = 0;
        this._failures = 0;
        this._flow = new AuthFlow({...flow, complete: dismissed => this.complete(dismissed)});
        this.connect('initiate', (_agent, actionId, message, iconName, cookie, userNames) =>
            this._flow.initiate(actionId, message, iconName, cookie, userNames));
        this.connect('cancel', () => this._flow.cancel());
    }

    // what the shell's agent has: the request open (language.js registers the agent again only while there is none)
    get _currentDialog() {
        return this._flow.current;
    }

    get flow() {
        return this._flow;
    }

    // An agent that does not register (polkit's object path still another's, polkitd not answering) tries again
    // until it does, REGISTER_RETRY_S apart, while it is on: without it, GNOME's dialog or none at all would ask
    enable() {
        if (this._registered || this._retryId)
            return;
        this._failures = 0;
        this._register();
    }

    _register() {
        try {
            if (this._failures)
                this._freePath();
            this.register();
            this._registered = true;
            if (this._failures)
                log(`vibeos: the lock screen's polkit agent registered after ${this._failures} failure(s)`);
        } catch (e) {
            const delay = REGISTER_RETRY_S[Math.min(this._failures, REGISTER_RETRY_S.length - 1)];
            if (!this._failures)
                logError(e, `vibeos: the lock screen's polkit agent did not register: again in ${delay} s`);
            this._failures++;
            this._retryId = GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, delay, () => {
                this._retryId = 0;
                this._register();
                return GLib.SOURCE_REMOVE;
            });
        }
    }

    // unregister() dismisses the request it has without a word to the flow (shell-polkit-authentication-agent.c):
    // the flow lets it go first, answering polkit itself
    disable() {
        this._flow.drop();
        if (this._retryId)
            GLib.source_remove(this._retryId);
        this._retryId = 0;
        if (!this._registered)
            return;
        this._registered = false;
        try {
            this.unregister();
        } catch (e) {
            logError(e, "vibeos: the lock screen's polkit agent did not unregister");
        }
    }

    destroy() {
        this.disable();
        this._flow.destroy();
    }
});

// The agent in the ComponentManager, and what the shell around it asks of it: 'changed' as a prompt shows or goes,
// `showing`, `layer` (the back gesture watches its touches) and back()
export class AuthPrompts extends Signals.EventEmitter {
    // secret: the OwnerSecret; keyguard: keyguard.js's Keyguard; manager: Main.componentManager; mode: Main.sessionMode
    constructor(secret, keyguard, manager = Main.componentManager, mode = Main.sessionMode) {
        super();
        this._manager = manager;
        this._mode = mode;
        this._stock = null;
        this._agent = new LockAuthAgent({secret, keyguard, ui, session: newSession,
            changed: () => this.emit('changed')}, () => this._stock?.disable());
        this._takeOver();
    }

    // the shell's agent off and set aside, this one in its place; one the manager makes later is set aside too, and
    // never turned on while this one is in
    // The shell's is turned off whatever the manager's record of the components that are on says: the record is
    // written only once every component of the mode has loaded (ui/components.js, _sessionModeUpdated()), and the
    // extension can start before that, with the shell's agent on already, on polkit's one object path for an agent.
    // Turned off only when the record listed it, it stayed on there, this one's register() found the path taken
    // ("An object is already exported for the interface org.freedesktop.PolicyKit1.AuthenticationAgent"), and GNOME's
    // password dialog asked for every admin prompt until the shell started again (a Galaxy S10e, 0.1.7). Turning off
    // one that is not on does nothing (its unregister() without a registration); it is turned off again before each
    // try of this one's after a failure.
    _takeOver() {
        const all = this._manager._allComponents;
        const wanted = (this._mode.components ?? []).includes('polkitAgent');
        this._stock = null;
        const setAside = agent => {
            if (!agent || agent === this._agent)
                return;
            this._stock = agent;
            // (an instance's own, over the class's: gone again with `delete`)
            agent.enable = () => {};
        };
        setAside(all.polkitAgent);
        this._stock?.disable();
        Object.defineProperty(all, 'polkitAgent', {
            configurable: true,
            enumerable: true,
            get: () => this._agent,
            set: setAside,
        });
        if (wanted)
            this._agent.enable();
    }

    get showing() {
        return this._agent?.flow.showing ?? false;
    }

    get layer() {
        return this._agent?.flow.current?.view?.layer ?? null;
    }

    back() {
        this._agent?.flow.back();
    }

    destroy() {
        if (!this._agent)
            return;
        const all = this._manager._allComponents;
        const wanted = (this._mode.components ?? []).includes('polkitAgent');
        this._agent.destroy();
        this._agent = null;
        delete all.polkitAgent;
        if (this._stock) {
            delete this._stock.enable;
            all.polkitAgent = this._stock;
            if (wanted)
                this._stock.enable();
        } else if (wanted) {
            this._manager._enableComponent?.('polkitAgent').catch(logError);
        }
        this._stock = null;
    }
}
