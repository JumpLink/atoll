// A display plugged into a locked phone stays off until the phone is unlocked (owner, 12-05: "if phone was locked - we
// show nothing at all, we do not even enable hdmi until unlocked"). Mutter turns a display on as it is plugged in, in
// the way the user last had it (monitors.xml): while locked it is turned off again at once, the screens without it
// (ApplyMonitorsConfig, temporary: monitors.xml keeps the user's), and black over it meanwhile. At the unlock it comes
// on as mutter had made it: its mode, scale, turn and place, the main display or not, mirrored or not.
//
// A display on while the phone was unlocked stays on through every lock (owner, 12-05: "if tv was connected and phone
// was locked after, we keep it on hdmi"): only the phone's own panel goes off and locks (keyguard.js, power.js).
// Unplugged, or turned off, it is new again: plugged in or on again while locked, it is held off as well. Until the
// first unlock after the shell starts (the session starts locked) the phone counts as locked.
import GLib from 'gi://GLib';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as Signals from 'resource:///org/gnome/shell/misc/signals.js';

import {displayConfig, STATE_TYPE} from './rotation.js';

const TEMPORARY = 1;            // MetaMonitorsConfigMethod
const LAYOUT_PHYSICAL = 2;      // the state's layout-mode: logical monitors in the modes' own pixels

export class ExternalHold extends Signals.EventEmitter {
    // keyguard: the lock screen ('changed', showing)
    constructor(keyguard) {
        super();
        this._keyguard = keyguard;
        this._manager = global.backend.get_monitor_manager();
        this._allowed = new Set();      // displays (connectors) on while the phone was unlocked, and on since
        this._held = new Map();         // connector -> how mutter had it as it came on: {lm, mode, with}
        this._covers = new Map();       // connector -> the black over it until it is off
        this._lockSeen = !!keyguard.showing;
        this._unlockedOnce = false;
        this._busy = false;
        this._again = false;
        this._destroyed = false;
        this._manager.connectObject('monitors-changed', () => this._sync(), this);
        keyguard.connectObject('changed', () => this._lockChanged(), this);
        this._sync();
    }

    // whether the phone counts as locked here: its lock screen up, or not yet passed since the shell started
    get locked() {
        return !this._unlockedOnce || !!this._keyguard.showing;
    }

    // whether @connector, a display plugged in, may show anything: on while unlocked (and on since)
    allows(connector) {
        return !this.locked || this._allowed.has(connector);
    }

    _lockChanged() {
        if (this._keyguard.showing)
            this._lockSeen = true;
        else if (this._lockSeen)
            this._unlockedOnce = true;
        this._sync();
    }

    // the phone's own panel: the built-in display (DSI), or with none built in (the desk rig's virtual monitors) the
    // first one
    _isPanel(monitor) {
        const all = this._manager.get_monitors();
        return monitor === (all.find(m => m.is_builtin()) ?? all[0]);
    }

    // the displays plugged in and on, by connector (a mirrored one too: it would show the phone's lock screen)
    _externalsOn() {
        return new Set(this._manager.get_monitors().filter(m => !this._isPanel(m) && m.is_active())
            .map(m => m.get_connector()));
    }

    _sync() {
        if (this._destroyed)
            return;
        const on = this._externalsOn();
        // off (unplugged, or turned off): new again when it comes back
        for (const connector of [...this._allowed]) {
            if (!on.has(connector))
                this._allowed.delete(connector);
        }
        const plugged = new Set(this._manager.get_monitors().filter(m => !this._isPanel(m))
            .map(m => m.get_connector()));
        for (const connector of [...this._held.keys()]) {
            if (!plugged.has(connector)) {
                console.log(`vibeos: tv: ${connector} unplugged while held off`);
                this._held.delete(connector);
            }
        }
        if (!this.locked) {
            for (const connector of on)
                this._allowed.add(connector);
        }
        const come = [...on].filter(connector => !this._allowed.has(connector));
        this._syncCovers(come);
        if (this.locked ? come.length : this._held.size)
            this._apply();
        this.emit('changed');
    }

    // ---- black over a display come on while locked, until it is off

    _syncCovers(connectors) {
        for (const [connector, cover] of this._covers) {
            if (!connectors.includes(connector)) {
                cover.destroy();
                this._covers.delete(connector);
            }
        }
        for (const connector of connectors) {
            const index = this._manager.get_monitor_for_connector(connector);
            const monitor = index >= 0 ? Main.layoutManager.monitors[index] : null;
            if (!monitor)
                continue;
            let cover = this._covers.get(connector);
            if (!cover) {
                cover = new St.Widget({name: 'vibeosHeldDisplay', reactive: true, style: 'background-color: black;'});
                // over every window, a fullscreen one too (chrome that does not trackFullscreen), and its input
                Main.layoutManager.addTopChrome(cover);
                this._covers.set(connector, cover);
            }
            cover.set_position(monitor.x, monitor.y);
            cover.set_size(monitor.width, monitor.height);
        }
    }

    // ---- the screens, with or without the displays held off

    // one at a time: what changed meanwhile is looked at again after it
    async _apply() {
        if (this._busy) {
            this._again = true;
            return;
        }
        this._busy = true;
        try {
            do {
                this._again = false;
                if (this.locked)
                    await this._holdOff();
                else
                    await this._giveBack();
            } while (this._again && !this._destroyed);
        } catch (e) {
            logError(e, 'vibeos: tv: the displays plugged in while locked');
        } finally {
            this._busy = false;
        }
    }

    async _state() {
        const [serial, monitors, logical, props] = (await displayConfig('GetCurrentState', null, STATE_TYPE))
            .recursiveUnpack();
        const current = connector => monitors.find(([spec]) => spec[0] === connector)?.[1]
            .find(mode => mode[6]['is-current']) ?? null;
        return {serial, monitors, logical, physical: props['layout-mode'] === LAYOUT_PHYSICAL, current};
    }

    // a logical monitor's size on the screens: its mode, scaled unless the layout is physical, turned
    static _size(state, lm) {
        const mode = state.current(lm[5][0][0]);
        if (!mode)
            return [0, 0];
        let [w, h] = [mode[1], mode[2]];
        if (!state.physical)
            [w, h] = [Math.round(w / lm[2]), Math.round(h / lm[2])];
        return lm[3] % 2 ? [h, w] : [w, h];
    }

    // the state's logical monitors as ApplyMonitorsConfig takes them: [x, y, scale, transform, primary,
    // [[connector, mode, {}]]], each monitor at its current mode
    static _asConfig(state, logical) {
        return logical.map(([x, y, scale, transform, primary, specs]) => [x, y, scale, transform, primary,
            specs.map(([connector]) => [connector, state.current(connector)[0], {}])]);
    }

    // moved so that the top left one is at 0,0, as mutter wants it
    static _normalized(config) {
        const x0 = Math.min(...config.map(lm => lm[0])), y0 = Math.min(...config.map(lm => lm[1]));
        return config.map(([x, y, ...rest]) => [x - x0, y - y0, ...rest]);
    }

    async _send(state, config, why) {
        console.log(`vibeos: tv: ${why}: ${config.map(([x, y, scale, transform, primary, ms]) =>
            `${ms.map(m => `${m[0]} ${m[1]}`).join(' + ')} at ${x},${y} x${scale} t${transform}${primary ? ' *' : ''}`)
            .join('; ')}`);
        await displayConfig('ApplyMonitorsConfig', new GLib.Variant('(uua(iiduba(ssa{sv}))a{sv})',
            [state.serial, TEMPORARY, config, {}]));
    }

    async _holdOff() {
        const state = await this._state();
        const off = [];
        for (const m of this._manager.get_monitors()) {
            const connector = m.get_connector();
            if (!this._isPanel(m) && m.is_active() && !this._allowed.has(connector))
                off.push(connector);
        }
        if (!off.length || !this.locked)
            return;
        // as mutter made each one: given back so at the unlock
        for (const connector of off) {
            const lm = state.logical.find(l => l[5].some(([c]) => c === connector));
            const mode = state.current(connector);
            if (!lm || !mode)
                continue;
            this._held.set(connector, {lm, mode: mode[0],
                with: lm[5].map(([c]) => c).filter(c => c !== connector)});
        }
        let config = [];
        for (const [x, y, scale, transform, primary, specs] of state.logical) {
            const keep = specs.filter(([c]) => !off.includes(c));
            if (keep.length)
                config.push([x, y, scale, transform, primary, keep.map(([c]) => [c, state.current(c)[0], {}])]);
        }
        if (!config.length) {
            console.warn(`vibeos: tv: ${off.join(', ')} on while locked, and nothing else on: left on, black`);
            return;
        }
        if (!config.some(lm => lm[4]))
            config[0][4] = true;
        config = ExternalHold._normalized(config);
        await this._send(state, config, `${off.join(', ')} came on while locked: off until the unlock`);
    }

    async _giveBack() {
        if (!this._held.size || this.locked)
            return;
        const state = await this._state();
        // the ones still plugged in, and still off
        const held = [...this._held].filter(([connector]) =>
            state.monitors.some(([spec]) => spec[0] === connector) && state.current(connector) === null);
        this._held.clear();
        if (!held.length)
            return;
        const base = ExternalHold._asConfig(state, state.logical);
        // as mutter had it: each one where it was, mirrored with what it mirrored
        let config = base.map(lm => [...lm.slice(0, 5), [...lm[5]]]);
        for (const [connector, {lm, mode, with: mirrored}] of held) {
            const into = mirrored.length ? config.find(l => l[5].some(([c]) => mirrored.includes(c))) : null;
            if (into) {
                into[5].push([connector, mode, {}]);
                continue;
            }
            if (lm[4])
                config.forEach(l => (l[4] = false));
            config.push([lm[0], lm[1], lm[2], lm[3], lm[4], [[connector, mode, {}]]]);
        }
        const names = held.map(([c]) => c).join(', ');
        try {
            await this._send(state, ExternalHold._normalized(config), `unlocked: ${names} on again`);
            return;
        } catch (e) {
            console.log(`vibeos: tv: ${names} where it was did not fit (${e.message}): beside the others`);
        }
        // where it was does not fit what the others are now (the panel turned meanwhile): to the right of them
        const fresh = await this._state();
        config = ExternalHold._asConfig(fresh, fresh.logical);
        let right = Math.max(0, ...fresh.logical.map(l => l[0] + ExternalHold._size(fresh, l)[0]));
        for (const [connector, {lm, mode}] of held) {
            config.push([right, 0, lm[2], lm[3], false, [[connector, mode, {}]]]);
            const m = fresh.monitors.find(([spec]) => spec[0] === connector)?.[1].find(x => x[0] === mode);
            const w = m ? lm[3] % 2 ? m[2] : m[1] : 0;
            right += Math.round(fresh.physical ? w : w / lm[2]);
        }
        await this._send(fresh, ExternalHold._normalized(config), `unlocked: ${names} on again, beside`);
    }

    destroy() {
        this._destroyed = true;
        this._manager.disconnectObject(this);
        this._keyguard.disconnectObject(this);
        for (const cover of this._covers.values())
            cover.destroy();
        this._covers.clear();
    }
}
