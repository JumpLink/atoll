// stayawake.sh's test: shell-atoll/stayawake.js on gjs alone, with stand-ins for gnome-session, logind, the tile, the
// power key and the lock screen.
//   A  nothing holds: the tile off, no subtitle, no icon; the power key goes to gsd-media-keys
//   B  a tap takes a suspend inhibitor under shell@atoll, a second tap gives it back
//   C  an app's suspend inhibitor: the tile stays off, the app's name is its subtitle, the icon shows; an idle-only
//      inhibitor and the tile's own are no holders
//   D  logind: a "block" sleep inhibitor holds; delay, block-weak and shutdown-only ones do not
//   E  held awake, the power key is the shell's: it locks an unlocked phone and does nothing on the lock screen
//   F  gnome-session's signal and the quick settings opening read again; an older read answering late loses
//   G  a refused inhibit leaves the tile off; destroy() gives the hold back, also one that answers after it
import GLib from 'gi://GLib';

import {APP_ID, StayAwake, SUSPEND, holders} from '../shell-atoll/stayawake.js';

let failures = 0;
function check(name, ok, detail = '') {
    console.log(`TEST ${ok ? 'PASS' : 'FAIL'} ${name} ${detail}`);
    if (!ok)
        failures++;
}
const flush = () => new Promise(resolve => GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));

function rig({locked = false, hookable = true, refuse = false, slowInhibit = false} = {}) {
    const t = {states: [], inhibitors: [], logind: [], calls: [], locks: 0, locked, watch: null, open: null,
        power: null, restored: false, destroyed: false, nextCookie: 7, pendingInhibit: null};
    const session = {
        inhibit: reason => {
            t.calls.push(['inhibit', reason]);
            const take = () => {
                if (refuse)
                    throw new Error('GDBus.Error: refused');
                const cookie = t.nextCookie++;
                t.inhibitors.push({appId: APP_ID, reason, flags: SUSPEND, cookie});
                return cookie;
            };
            if (slowInhibit)
                return new Promise((resolve, reject) => (t.pendingInhibit = () => {
                    try {
                        resolve(take());
                    } catch (e) {
                        reject(e);
                    }
                }));
            return Promise.resolve().then(take);
        },
        uninhibit: async cookie => {
            t.calls.push(['uninhibit', cookie]);
            t.inhibitors = t.inhibitors.filter(i => i.cookie !== cookie);
        },
        inhibitors: async () => t.inhibitors.map(({appId, reason, flags}) => ({appId, reason, flags})),
        watch: callback => {
            t.watch = callback;
            return () => (t.watch = null);
        },
    };
    t.part = new StayAwake({
        makeToggle: onTap => {
            t.tap = onTap;
            return {setState: s => t.states.push(s), destroy: () => (t.destroyed = true)};
        },
        onOpen: callback => {
            t.open = callback;
            return () => (t.open = null);
        },
        hookPowerKey: handler => {
            if (!hookable)
                return null;
            t.power = handler;
            return () => (t.restored = true);
        },
        isLocked: () => t.locked,
        lock: () => t.locks++,
        session,
        logind: async () => t.logind,
        appName: id => ({'org.gnome.Clocks': 'Clocks'})[id] ?? id,
    });
    t.last = () => t.states.at(-1);
    return t;
}

// ---- A ----
{
    const t = rig();
    await flush();
    const s = t.last();
    check('A off, no holders', s.own === false && s.holders.length === 0, JSON.stringify(s));
    check('A the power key is not taken', t.power() === false && t.locks === 0);
    t.part.destroy();
}

// ---- B ----
{
    const t = rig();
    await flush();
    t.tap();
    await flush();
    await flush();
    check('B a tap holds', t.last().own === true && t.part.awake, JSON.stringify(t.last()));
    const held = t.inhibitors.find(i => i.appId === APP_ID);
    check('B under shell@atoll with the suspend flag', held?.flags === SUSPEND && held.reason === 'Stay Awake is on',
        JSON.stringify(held));
    check('B its own hold is no holder', t.last().holders.length === 0, JSON.stringify(t.last()));
    t.tap();
    await flush();
    await flush();
    check('B a second tap gives it back', t.last().own === false && t.inhibitors.length === 0 &&
        t.calls.at(-1).join() === 'uninhibit,7', JSON.stringify(t.calls));
    t.part.destroy();
}

// ---- C ----
{
    check('C an app by its name', holders([{appId: 'org.gnome.Clocks', flags: SUSPEND | 8}], []).join() ===
        'org.gnome.Clocks');
    check('C idle only is no holder', holders([{appId: 'org.gnome.Totem', flags: 8}], []).length === 0);
    check('C the tile\'s own is no holder', holders([{appId: APP_ID, flags: SUSPEND}], []).length === 0);
    check('C twice is once', holders([{appId: 'a', flags: 4}, {appId: 'a', flags: 12}], []).join() === 'a');
    const t = rig();
    t.inhibitors.push({appId: 'org.gnome.Clocks', reason: 'Timer', flags: SUSPEND, cookie: 1});
    t.watch();
    await flush();
    await flush();
    const s = t.last();
    check('C the tile stays off and names the app', s.own === false && s.holders.join() === 'Clocks', JSON.stringify(s));
    check('C held awake by the app', t.part.awake);
    t.tap();
    await flush();
    await flush();
    check('C a tap adds its own hold', t.last().own === true && t.last().holders.join() === 'Clocks',
        JSON.stringify(t.last()));
    t.part.destroy();
}

// ---- D ----
{
    const l = (what, mode, who) => ({what, who, why: '', mode});
    check('D block sleep holds', holders([], [l('sleep', 'block', 'Software update')]).join() === 'Software update');
    check('D shutdown:sleep block holds', holders([], [l('shutdown:sleep', 'block', 'apt')]).join() === 'apt');
    check('D delay, block-weak, shutdown and keys do not',
        holders([], [l('sleep', 'delay', 'NetworkManager'), l('sleep', 'block-weak', 'user'),
            l('shutdown', 'block', 'x'), l('handle-power-key:handle-suspend-key', 'block', 'user')]).length === 0);
}

// ---- E ----
{
    const t = rig();
    t.tap();
    await flush();
    await flush();
    check('E held: the press is the shell\'s and locks', t.power() === true && t.locks === 1, `${t.locks}`);
    t.locked = true;
    check('E on the lock screen: taken, no second lock', t.power() === true && t.locks === 1, `${t.locks}`);
    t.part.destroy();
    check('E destroy restores the power key', t.restored);

    const u = rig({hookable: false});
    await flush();
    check('E without the service: still a tile', u.states.length > 0);
    u.part.destroy();
}

// ---- F ----
{
    const t = rig();
    await flush();
    t.logind.push({what: 'sleep', who: 'Installer', why: '', mode: 'block'});
    check('F logind not read before the menu opens', t.last().holders.length === 0);
    t.open();
    await flush();
    await flush();
    check('F read when the menu opens', t.last().holders.join() === 'Installer', JSON.stringify(t.last()));

    // an older read that answers after a newer one is dropped
    let releaseOld;
    const old = new Promise(resolve => (releaseOld = resolve));
    let n = 0;
    const session = t.part._session;
    const inhibitors = session.inhibitors;
    session.inhibitors = () => n++ === 0 ? old.then(() => [{appId: 'stale', flags: SUSPEND}]) : inhibitors();
    t.part.refresh();
    t.part.refresh();
    await flush();
    await flush();
    releaseOld();
    await flush();
    await flush();
    check('F the later read wins', !t.last().holders.includes('stale'), JSON.stringify(t.last()));
    session.inhibitors = inhibitors;
    t.part.destroy();
    check('F destroy disconnects', t.open === null && t.watch === null && t.destroyed);
}

// ---- G ----
{
    const t = rig({refuse: true});
    t.tap();
    await flush();
    await flush();
    check('G refused: off', t.last().own === false && !t.part.awake);
    t.part.destroy();

    const h = rig();
    h.tap();
    await flush();
    await flush();
    h.part.destroy();
    await flush();
    check('G destroy gives the hold back', h.inhibitors.length === 0 && h.calls.at(-1)[0] === 'uninhibit',
        JSON.stringify(h.calls));

    const s = rig({slowInhibit: true});
    s.tap();
    await flush();
    s.part.destroy();
    s.pendingInhibit();
    await flush();
    await flush();
    check('G a hold that answers after destroy is given back', s.inhibitors.length === 0, JSON.stringify(s.calls));
}

console.log(failures === 0 ? 'TEST ALL PASSED' : `TEST ${failures} FAILED`);
imports.system.exit(failures === 0 ? 0 : 1);
