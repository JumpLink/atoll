// admin-agent-hooks.js: admin-agent.sh puts it in its copy of the extension, imported by extension.js before anything
// else, so that it runs before the extension's enable() (an automation script's init() may come after it). By
// AGENT_CASE, the order the extension starts in:
//   in-order     the shell's record of its components on (Main.componentManager._enabledComponents) lists the
//                polkit agent before the extension starts: the extension's modules wait for it
//   late-record  the record held back, empty, until 2 s after the extension's takeover
//   refused      as in-order (the stand-in polkitd refuses the lock screen's agent twice)
// Every register() and unregister() of the shell's polkit agents (GNOME's, components/polkitAgent.js, and the lock
// screen's, authprompt.js) is traced, with how things stood at the takeover: the first unregister() of GNOME's or
// register() of the lock screen's. polkit's helper is a stand-in (authprompt.js's newSession() makes a Helper in the
// test's copy) that asks at once, as polkit-agent-helper-1 does with pam_unix, and authorizes 1234. What admin-agent.js
// reads is in globalThis.adminAgentTest.
import GLib from 'gi://GLib';
import Shell from 'gi://Shell';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as Signals from 'resource:///org/gnome/shell/misc/signals.js';

const CASE = GLib.getenv('AGENT_CASE') ?? 'in-order';
const SLOW = Number(GLib.getenv('VIBEOS_TEST_SLOW') ?? '1');
const POLKITD = GLib.getenv('AGENT_POLKITD_LOG');
const PIN = '1234';

const t0 = GLib.get_monotonic_time();
const at = () => `${((GLib.get_monotonic_time() - t0) / 1e6).toFixed(1)} s`;
const state = globalThis.adminAgentTest = {calls: [], takeover: null, notes: []};

// the agents the stand-in polkitd has registered now (admin-agent-polkitd.js's lines)
export function registered() {
    let lines = [];
    try {
        lines = new TextDecoder().decode(GLib.file_get_contents(POLKITD)[1]).split('\n');
    } catch {}
    return lines.reduce((n, l) => n + (l.startsWith('register ') ? 1 : 0) - (l.startsWith('unregister ') ? 1 : 0), 0);
}

class Helper extends Signals.EventEmitter {
    initiate() {
        this._cancelled = false;
        GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
            if (!this._cancelled)
                this.emit('request', 'Password: ', false);
            return GLib.SOURCE_REMOVE;
        });
    }

    response(text) {
        GLib.timeout_add(GLib.PRIORITY_DEFAULT, 200, () => {
            if (!this._cancelled)
                this.emit('completed', text === PIN);
            return GLib.SOURCE_REMOVE;
        });
    }

    cancel() {
        this._cancelled = true;
    }
}
globalThis.adminAgentHelper = () => new Helper();

// the record empty until the returned release(): then the shell's, written again through whatever took the property
// over since (the extension's ComponentSync), as the shell's late write would be
function holdRecord() {
    const manager = Main.componentManager;
    let record = manager._enabledComponents;
    let written = record.length > 0;
    let held = true;
    const get = () => (held ? [] : record);
    Object.defineProperty(manager, '_enabledComponents', {
        configurable: true,
        enumerable: true,
        get,
        set: value => {
            record = value;
            written = true;
        },
    });
    state.notes.push(`the record held back at ${at()} (it was [${record}])`);
    return () => {
        held = false;
        if (Object.getOwnPropertyDescriptor(manager, '_enabledComponents')?.get === get) {
            delete manager._enabledComponents;
            manager._enabledComponents = record;
        } else if (written) {
            manager._enabledComponents = record;
        }
        state.notes.push(`the record written at ${at()}: [${record}]`);
    };
}

const release = CASE === 'late-record' ? holdRecord() : null;

const proto = Shell.PolkitAuthenticationAgent.prototype;
for (const what of ['register', 'unregister']) {
    const real = proto[what];
    proto[what] = function (...args) {
        const who = this.constructor.name === 'LockAuthAgent' ? 'the lock screen\'s'
            : this.constructor.name === 'AuthenticationAgent' ? 'GNOME\'s' : this.constructor.name;
        if (!state.takeover && (who === 'the lock screen\'s' ? what === 'register' : what === 'unregister')) {
            state.takeover = {at: at(), registered: registered(),
                record: [...Main.componentManager._enabledComponents]};
            if (release) {
                GLib.timeout_add(GLib.PRIORITY_DEFAULT, 2000 * SLOW, () => {
                    release();
                    return GLib.SOURCE_REMOVE;
                });
            }
        }
        try {
            const result = real.call(this, ...args);
            state.calls.push({who, what, ok: true, at: at()});
            return result;
        } catch (e) {
            state.calls.push({who, what, ok: false, error: e.message, at: at()});
            throw e;
        }
    };
}

// in-order, refused: the extension's modules, and so its enable(), wait for the record to list the polkit agent (60 s
// at most)
if (CASE !== 'late-record') {
    const end = Date.now() + 60000 * SLOW;
    await new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, 100, () => {
        if (!Main.componentManager._enabledComponents.includes('polkitAgent') && Date.now() < end)
            return GLib.SOURCE_CONTINUE;
        resolve();
        return GLib.SOURCE_REMOVE;
    }));
    state.notes.push(`the extension went on at ${at()}, the record [${Main.componentManager._enabledComponents}]`);
}
// to the log at once (the test's own lines come at its end): a stage shown before the extension's enable() is a start
// the test does not mean, and one a busy desk can give
log(`admin-agent: the extension goes on at ${at()}, the stage ${Main.layoutManager._stageShown ? 'SHOWN' : 'hidden'}`);
