// A flashlight toggle in GNOME's quick settings, for the phone's torch LED. The toggle itself is flashlighttoggle.js
// (GNOME's QuickToggle); this part finds the LED, writes it and keeps the toggle in step with it.
//
// The LED is found as VibeOS's state.js (findTorch) finds it, and as gmobile and Phosh do: the kernel names it
// devicename:colour:function, with the function "torch" or "flash". A phone with two (the OnePlus 6T has white:flash and
// yellow:flash) lights one, the white if there is one. It is lit at a quarter of its range, as VibeOS's tile does.
//
// Writing: through logind's Session.SetBrightness('leds', ...), as VibeOS's setTorch does. logind lets the active
// session set its seat's LEDs, so neither a udev rule nor a group is needed; the LED's own file (root:feedbackd 664 on
// the 6T) is not written by this part. Atoll relies on the user's session being the active one on its seat.
//
// Sysfs sends no inotify events, so the toggle is read back when the quick settings open, and after each write; it shows
// what the LED is at, not what was asked for. Disabling the extension turns the LED off only if this part turned it on
// and it still burns.
//
// Not here: VibeOS's floor from gmobile's hwdb (GM_TORCH_MIN_BRIGHTNESS; the level is at least 1), a brightness level
// to choose, and the second LED of a pair (it stays as it is).
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

export const LEDS_DIR = '/sys/class/leds';
export const FUNCTIONS = ['torch', 'flash'];
export const SHARE = 0.25;

// the integer in a sysfs file, null if it cannot be read or is none
function readInt(path) {
    try {
        const [ok, bytes] = GLib.file_get_contents(path);
        const value = ok ? parseInt(new TextDecoder().decode(bytes)) : NaN;
        return Number.isNaN(value) ? null : value;
    } catch {
        return null;
    }
}

// The torch LED under @dir as {name, path, level}, or null for a phone without one. Of several, the "torch" function
// before "flash", and within one the white before the others, then by name.
export function findTorch(dir = LEDS_DIR) {
    const names = [];
    try {
        const entries = GLib.Dir.open(dir, 0);
        let name;
        while ((name = entries.read_name()) !== null)
            names.push(name);
    } catch {
        return null;
    }
    names.sort((a, b) => (b.includes(':white:') - a.includes(':white:')) || (a < b ? -1 : a > b ? 1 : 0));
    for (const fn of FUNCTIONS) {
        for (const name of names.filter(n => n.split(':').at(-1) === fn)) {
            const max = readInt(`${dir}/${name}/max_brightness`);
            if (max === null || max <= 0)
                continue;
            return {name, path: `${dir}/${name}/brightness`, level: Math.min(max, Math.max(1, Math.round(max * SHARE)))};
        }
    }
    return null;
}

// logind's SetBrightness for the active session; resolves when it is done, rejects with the error
export function logindSetBrightness(name, value) {
    return new Promise((resolve, reject) => Gio.DBus.system.call('org.freedesktop.login1',
        '/org/freedesktop/login1/session/auto', 'org.freedesktop.login1.Session', 'SetBrightness',
        new GLib.Variant('(ssu)', ['leds', name, value]), null, Gio.DBusCallFlags.NONE, -1, null, (bus, res) => {
            try {
                bus.call_finish(res);
                resolve();
            } catch (e) {
                reject(e);
            }
        }));
}

export class Flashlight {
    // Everything the shell gives is handed in, so that the decisions run outside it (tests/flashlight-test.js):
    //   makeToggle   (onTap) => {setState('on' | 'off' | 'unavailable'), destroy()}; not called without a torch LED
    //   onOpen       (callback) => disconnect: calls back whenever the quick settings open
    //   ledsDir, setBrightness(name, value) => Promise
    constructor({makeToggle, onOpen, ledsDir = LEDS_DIR, setBrightness = logindSetBrightness}) {
        this._setBrightness = setBrightness;
        this._torch = findTorch(ledsDir);
        this._lit = false;              // this part turned it on, and has not turned it off
        this._failed = false;           // the last write was refused
        this._toggle = null;
        this._disconnect = null;
        this._state = 'unavailable';
        if (!this._torch)
            return;
        this._toggle = makeToggle(() => this._tapped());
        this._disconnect = onOpen(() => {
            this._failed = false;
            this._sync();
        });
        this._sync();
    }

    get available() {
        return this._torch !== null;
    }

    get state() {
        return this._state;
    }

    destroy() {
        this._disconnect?.();
        this._disconnect = null;
        if (this._lit && readInt(this._torch.path) > 0)
            this._setBrightness(this._torch.name, 0).catch(e => console.error(`Atoll: flashlight not turned off: ${e}`));
        this._lit = false;
        this._toggle?.destroy();
        this._toggle = null;
    }

    _show(state) {
        this._state = state;
        this._toggle?.setState(state);
    }

    // what the LED is at now
    _sync() {
        const level = readInt(this._torch.path);
        if (this._failed || level === null)
            this._show('unavailable');
        else
            this._show(level > 0 ? 'on' : 'off');
        if (!(level > 0))
            this._lit = false;
    }

    async _tapped() {
        if (!this._toggle || this._state === 'unavailable')
            return;
        const on = this._state !== 'on';
        this._show(on ? 'on' : 'off');
        try {
            await this._setBrightness(this._torch.name, on ? this._torch.level : 0);
            this._lit = on;
        } catch (e) {
            console.error(`Atoll: flashlight: ${e.message ?? e}`);
            this._failed = true;
        }
        if (this._toggle)
            this._sync();
    }
}
