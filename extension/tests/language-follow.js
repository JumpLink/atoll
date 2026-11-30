// language.js against stand-ins: the shell's environment and C locale, its polkit agent as the component manager has
// it, the session mode and the session bus's vibeos.Locale.Changed. Russian to English as Settings sends it: the
// shell's language variables take the new values (the ones the change unsets, unset), its locale is set again once,
// and the agent registers again with the new LANG (what polkitd translates its prompts by), never while a prompt is
// up or the session is locked, but as soon as neither is so. The same language again, a change without LANG and an
// agent that is off change nothing. language-follow.sh runs it.
import GLib from 'gi://GLib';
import System from 'system';

import {LanguageFollow} from './language.js';

let failed = 0;
const check = (what, ok) => {
    print(`${ok ? 'ok' : 'FAILED'}: ${what}`);
    if (!ok)
        failed++;
};

// what Settings sends for English (vibeos_locale_session_environment, the language's own region)
const ENGLISH = ['LANG=en_US.UTF-8', 'LANGUAGE=', 'LC_ALL=', 'LC_MESSAGES=', 'LC_TIME=', 'LC_NUMERIC=',
    'LC_MONETARY=', 'LC_MEASUREMENT=', 'LC_PAPER='];

class Process {
    constructor(env) {
        this.env = new Map(Object.entries(env));
        this.locales = 0;
    }

    get(name) {
        return this.env.get(name) ?? null;
    }

    set(name, value) {
        this.env.set(name, value);
    }

    unset(name) {
        this.env.delete(name);
    }

    setlocale() {
        this.locales++;
    }
}

class Bus {
    constructor() {
        this.handler = null;
    }

    subscribe(handler) {
        this.handler = handler;
        return () => {
            this.handler = null;
        };
    }

    send(environment) {
        this.handler?.(environment);
    }
}

// components/polkitAgent.js as far as language.js sees it: enable() registers (with the process's LANG then, as
// libpolkit-agent does), disable() unregisters and dismisses a request it has
class Agent {
    constructor(process) {
        this._process = process;
        this._currentDialog = null;
        this.calls = [];
        this.registeredWith = 'ru_RU.UTF-8';
        this.dismissed = 0;
    }

    enable() {
        this.calls.push('enable');
        this.registeredWith = this._process.get('LANG');
    }

    disable() {
        this.calls.push('disable');
        if (this._currentDialog)
            this.dismissed++;
    }
}

function setUp(enabled = ['polkitAgent', 'keyring']) {
    const process = new Process({LANG: 'ru_RU.UTF-8', LANGUAGE: 'ru', LC_MESSAGES: 'ru_RU.UTF-8', HOME: '/home/x'});
    const agent = new Agent(process);
    const manager = {_allComponents: {polkitAgent: agent}, _enabledComponents: enabled};
    const mode = {isLocked: false};
    const bus = new Bus();
    const follow = new LanguageFollow(manager, mode, process, bus);
    return {process, agent, manager, mode, bus, follow};
}

const wait = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));

async function main() {
    {
        const {process, agent, bus, follow} = setUp();
        bus.send(ENGLISH);
        check('English: LANG en_US.UTF-8', process.get('LANG') === 'en_US.UTF-8');
        check('English: LANGUAGE and LC_MESSAGES unset', process.get('LANGUAGE') === null &&
            process.get('LC_MESSAGES') === null);
        check('English: nothing else touched', process.get('HOME') === '/home/x' && !process.env.has('LC_TIME'));
        check('English: the locale set again once', process.locales === 1);
        check('English: the agent registered again, in English', JSON.stringify(agent.calls) ===
            '["disable","enable"]' && agent.registeredWith === 'en_US.UTF-8');
        bus.send(ENGLISH);
        check('the same again: nothing more', process.locales === 1 && agent.calls.length === 2);
        bus.send(['LANGUAGE=de', 'LC_ALL=']);
        check('no LANG: ignored', process.get('LANGUAGE') === null && process.locales === 1);
        follow.destroy();
        bus.send(['LANG=de_DE.UTF-8']);
        check('destroyed: no longer followed', process.get('LANG') === 'en_US.UTF-8' && bus.handler === null);
    }
    {
        const {agent, bus, follow} = setUp();
        agent._currentDialog = {};
        bus.send(ENGLISH);
        check('a prompt up: the agent left alone', agent.calls.length === 0 && agent.dismissed === 0);
        await wait(3500);
        check('still up after a retry: still alone', agent.calls.length === 0);
        agent._currentDialog = null;
        await wait(3500);
        check('the prompt gone: registered again, in English', JSON.stringify(agent.calls) ===
            '["disable","enable"]' && agent.registeredWith === 'en_US.UTF-8' && agent.dismissed === 0);
        follow.destroy();
    }
    {
        const {agent, mode, bus, follow} = setUp();
        mode.isLocked = true;
        bus.send(ENGLISH);
        check('locked: the agent left alone', agent.calls.length === 0);
        mode.isLocked = false;
        await wait(3500);
        check('unlocked: registered again', JSON.stringify(agent.calls) === '["disable","enable"]');
        follow.destroy();
    }
    {
        const {agent, mode, bus, follow} = setUp();
        mode.isLocked = true;
        bus.send(ENGLISH);
        follow.destroy();
        mode.isLocked = false;
        await wait(3500);
        check('destroyed while waiting: the retry gone', agent.calls.length === 0);
    }
    {
        const {process, agent, bus, follow} = setUp(['keyring']);
        bus.send(ENGLISH);
        check('agent off: the shell in English all the same', process.get('LANG') === 'en_US.UTF-8' &&
            process.locales === 1);
        check('agent off: not turned on', agent.calls.length === 0);
        follow.destroy();
    }
    {
        const process = new Process({LANG: 'ru_RU.UTF-8'});
        const bus = new Bus();
        const follow = new LanguageFollow({_allComponents: {}, _enabledComponents: []}, {isLocked: false}, process,
            bus);
        bus.send(ENGLISH);
        check('no agent made yet: the shell in English, nothing else', process.get('LANG') === 'en_US.UTF-8');
        follow.destroy();
    }
}

const loop = new GLib.MainLoop(null, false);
main().catch(e => {
    logError(e);
    failed++;
}).finally(() => loop.quit());
loop.run();
System.exit(failed ? 1 : 0);
