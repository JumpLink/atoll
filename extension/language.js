import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Gettext from 'gettext';

// A new language from Settings, in the shell itself as far as its password prompt goes.
// Settings changes the session's language at once (libvibeos's vibeos-locale.h): systemd's user manager and the session
// bus start programs in it from then on, and the running ones that follow it hear vibeos.Locale.Changed (as) at
// /vibeos/Locale, the environment as NAME=VALUE strings (an empty VALUE: unset). The shell went on in the language it
// started in, and so did its polkit agent (components/polkitAgent.js), which tells polkitd its LANG once, as it
// registers (libpolkit-agent), and polkitd puts each prompt's message in that language; the prompt's own words are the
// shell's gettext's (owner, 11-29: English set, and the password for Software's install was asked for in Russian).
// Here the shell takes the new language variables, its C locale is set again from them (the main loop's: the signal
// is handled there), and gettext puts every string asked for from then on in the new language; then the agent
// registers again, which polkitd takes the language from. The next prompt is in the new language throughout.
// The agent's unregister() dismisses the request it has (shell-polkit-authentication-agent.c), so it is never
// registered again while a prompt is up, or while the session is locked, where the agent holds a request back until
// the unlock with no dialog yet; it waits for both, looking again every RETRY_S seconds. An agent that is off then
// registers in the new language when it is turned on. The shell's other text, on the screen already, stays as it is
// until the shell starts again (notes-for-0.1.7.txt).
const LOCALE_PATH = '/vibeos/Locale';
const LOCALE_INTERFACE = 'vibeos.Locale';
const RETRY_S = 2;

// the variables the session's language is in (vibeos-locale.c's): the only ones a change sets, whoever sends it
const VARIABLES = ['LANG', 'LANGUAGE', 'LC_ALL', 'LC_MESSAGES', 'LC_TIME', 'LC_NUMERIC', 'LC_MONETARY',
    'LC_MEASUREMENT', 'LC_PAPER'];

// the shell's own environment and C locale; the test stands in for them
const shellProcess = {
    get: name => GLib.getenv(name),
    set: (name, value) => GLib.setenv(name, value, true),
    unset: name => GLib.unsetenv(name),
    setlocale: () => Gettext.setlocale(Gettext.LocaleCategory.ALL, ''),
};

// the session bus's vibeos.Locale.Changed: handler(environment) on each; returns the function that stops it
const sessionBus = {
    subscribe(handler) {
        const bus = Gio.DBus.session;
        const id = bus.signal_subscribe(null, LOCALE_INTERFACE, 'Changed', LOCALE_PATH, null,
            Gio.DBusSignalFlags.NONE, (_bus, _sender, _path, _iface, _signal, params) => {
                if (params.get_type_string() === '(as)')
                    handler(params.deepUnpack()[0]);
            });
        return () => bus.signal_unsubscribe(id);
    },
};

export class LanguageFollow {
    // manager: Main.componentManager, mode: Main.sessionMode; process, bus: see shellProcess and sessionBus
    constructor(manager, mode, process = shellProcess, bus = sessionBus) {
        this._manager = manager;
        this._mode = mode;
        this._process = process;
        this._pending = false;
        this._retryId = 0;
        this._unsubscribe = bus.subscribe(environment => {
            try {
                this._changed(environment);
            } catch (e) {
                logError(e, 'vibeos: the shell in the new language');
            }
        });
    }

    // the session's language is @environment's now: the shell's environment and C locale take it (as
    // vibeos_locale_set_session's apply() does in a program of VibeOS's own), and the agent registers again
    _changed(environment) {
        const values = new Map();
        for (const entry of environment) {
            const eq = entry.indexOf('=');
            if (eq > 0)
                values.set(entry.slice(0, eq), entry.slice(eq + 1));
        }
        // a language there must be: a change that leaves LANG unset is no session's
        if (!values.get('LANG'))
            return;
        let changed = false;
        for (const name of VARIABLES) {
            if (!values.has(name))
                continue;
            const value = values.get(name);
            const was = this._process.get(name) ?? '';
            if (value === was)
                continue;
            if (value)
                this._process.set(name, value);
            else
                this._process.unset(name);
            changed = true;
        }
        if (!changed)
            return;
        this._process.setlocale();
        this._pending = true;
        this._register();
    }

    _register() {
        if (!this._pending)
            return;
        const agent = this._manager._allComponents?.polkitAgent;
        // not made yet, or off: it registers in the new language as it is turned on
        if (!agent || !(this._manager._enabledComponents ?? []).includes('polkitAgent')) {
            this._pending = false;
            return;
        }
        if (agent._currentDialog || this._mode.isLocked) {
            this._retryId ||= GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, RETRY_S, () => {
                this._retryId = 0;
                this._register();
                return GLib.SOURCE_REMOVE;
            });
            return;
        }
        this._pending = false;
        agent.disable();
        agent.enable();
    }

    destroy() {
        this._unsubscribe?.();
        this._unsubscribe = null;
        if (this._retryId)
            GLib.source_remove(this._retryId);
        this._retryId = 0;
        this._pending = false;
    }
}
