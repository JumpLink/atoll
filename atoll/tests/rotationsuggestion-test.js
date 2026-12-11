// rotationsuggestion.sh's test: shell-atoll/rotationsuggestion.js on gjs alone, with VibeOS's real turns.js and stand-ins
// for the settings, the shell's conditions, the button, the accelerometer, mutter's display config and the timer.
//   A  where the button goes for a reading: corner and turn, none held as the panel is, lying flat or upside down
//   B  the accelerometer is claimed only while it may show: key on, orientation lock on, the shell's conditions
//   C  a reading shows the button once (corner, turn); the timeout fades it; turning back takes it away at once
//   D  a tap turns the panel with a temporary monitor config to the way the phone is held, and the lock stays on
//   E  the key off: never shown, whatever the phone does; turned off while shown: gone; no touchscreen schema: never
//   F  destroy() lets go of the accelerometer and the signals
import GLib from 'gi://GLib';

import {RotationSuggestion, suggestionFor, buttonPosition, SUGGEST_MS, KEY} from '../shell-atoll/rotationsuggestion.js';

const DIR = GLib.path_get_dirname(GLib.filename_from_uri(import.meta.url)[0]);
const turns = await import(`file://${GLib.build_filenamev([DIR, '..', '..', 'extension'])}/turns.js`);

let failures = 0;
function check(name, ok, detail = '') {
    console.log(`TEST ${ok ? 'PASS' : 'FAIL'} ${name} ${detail}`);
    if (!ok)
        failures++;
}

class FakeSettings {
    constructor(values) {
        this.values = values;
        this.handlers = new Map();
        this.next = 1;
    }

    get_boolean(key) {
        return this.values[key];
    }

    connect(name, fn) {
        this.handlers.set(this.next, [name, fn]);
        return this.next++;
    }

    disconnect(id) {
        this.handlers.delete(id);
    }

    set(key, value) {
        this.values[key] = value;
        for (const [n, fn] of [...this.handlers.values()]) {
            if (n === `changed::${key}`)
                fn();
        }
    }
}

const flush = async () => {
    for (let i = 0; i < 20; i++)
        await null;
};

// a phone's panel (1080x2280 at transform @transform) for GetCurrentState
function state(transform, naturalLandscape = false) {
    const [w, h] = naturalLandscape ? [2280, 1080] : [1080, 2280];
    const spec = ['DSI-1', 'v', 'p', 's'];
    const monitors = [[spec, [['m0', w, h, 60, 3, [1], {'is-current': true}]]]];
    const logical = [[0, 0, 3, transform, true, [spec], {}]];
    return {recursiveUnpack: () => [7, monitors, logical]};
}

function make({panel = 0, key = true, lock = true, touchscreen = true, ok = true, naturalLandscape = false} = {}) {
    const t = {
        panel, applied: [], buttons: [], watchers: [], timers: new Map(), nextTimer: 1, shows: [], hides: [],
        settings: new FakeSettings({[KEY]: key}),
        touchscreen: touchscreen ? new FakeSettings({'orientation-lock': lock}) : null,
        conditions: {
            okValue: ok,
            ok() {
                return this.okValue;
            },
            connect(cb) {
                this.cb = cb;
                return () => {
                    this.cb = null;
                };
            },
            change(v) {
                this.okValue = v;
                this.cb?.();
            },
        },
    };
    t.part = new RotationSuggestion({
        turns, settings: t.settings, touchscreen: t.touchscreen, conditions: t.conditions,
        makeButton: onTap => {
            const button = {
                onTap,
                show: (corner, angle) => t.shows.push([corner, angle]),
                hide: fade => t.hides.push(fade),
                destroy: () => {},
            };
            t.buttons.push(button);
            return button;
        },
        watchSensor: onReading => {
            const w = {onReading, stopped: false, stop() {
                this.stopped = true;
            }};
            t.watchers.push(w);
            return w;
        },
        displayConfig: async (method, params) => {
            if (method === 'GetCurrentState')
                return state(t.panel, naturalLandscape);
            t.applied.push([method, params.recursiveUnpack()]);
            return null;
        },
        timers: {
            add: (ms, fn) => {
                t.timers.set(t.nextTimer, [ms, fn]);
                return t.nextTimer++;
            },
            remove: id => t.timers.delete(id),
        },
    });
    t.live = () => t.watchers.filter(w => !w.stopped);
    t.read = async reading => {
        t.live().at(-1).onReading(reading);
        await flush();
    };
    return t;
}

// ---- A ----
const corner = (c, r, nl = false) => {
    const s = suggestionFor(c, r, nl, turns);
    return s ? `${s.target}/${s.corner}/${s.angle}` : null;
};
check('A the phone turned left (right side up): bottom-left corner, screen turns clockwise',
    corner(0, 'right-up') === '3/3/90', corner(0, 'right-up'));
check('A the phone turned right (left side up): top-right corner, screen turns anticlockwise',
    corner(0, 'left-up') === '1/1/-90', corner(0, 'left-up'));
check('A held as the panel is: none', corner(0, 'normal') === null);
check('A upside down: none', corner(0, 'bottom-up') === null);
check('A lying flat (undefined): none', corner(0, 'undefined') === null);
check('A no panel read yet: none', corner(null, 'right-up') === null);
check('A back from sideways to upright is offered too (bottom-right of the upright phone)',
    corner(3, 'normal') === '0/1/-90', corner(3, 'normal'));
check('A a landscape-natural panel: upright is t1, so the sensor\'s normal is a quarter turn away',
    corner(1, 'normal', true) !== null && corner(1, 'left-up', true) === null, `${corner(1, 'normal', true)} ${corner(1, 'left-up', true)}`);
const m = {x: 0, y: 0, width: 1080, height: 2280};
const [bx, by] = buttonPosition(2, m, 100);
check('A the bottom-right corner is inside the screen', bx + 100 <= 1080 && by + 100 <= 2280 && bx > 540 && by > 1140, `${bx},${by}`);

// ---- B ----
let t = make({key: false});
check('B key off: no accelerometer', t.watchers.length === 0);
t.part.destroy();
t = make({lock: false});
check('B orientation lock off (auto-rotate on): no accelerometer', t.watchers.length === 0);
t.part.destroy();
t = make({touchscreen: false});
check('B no touchscreen schema: no accelerometer', t.watchers.length === 0);
t.part.destroy();
t = make({ok: false});
check('B screen off / locked / not touch / TV / no app: no accelerometer', t.watchers.length === 0);
t.conditions.change(true);
check('B the conditions come true: claimed', t.live().length === 1);
t.conditions.change(false);
check('B the conditions end: let go', t.live().length === 0 && t.watchers[0].stopped);
t.conditions.change(true);
t.touchscreen.set('orientation-lock', false);
check('B auto-rotate turned on: let go', t.live().length === 0);
t.touchscreen.set('orientation-lock', true);
check('B auto-rotate turned off: claimed again', t.live().length === 1);
t.part.destroy();

// ---- C ----
t = make();
await flush();
await t.read('normal');
check('C held as the panel is: no button', t.shows.length === 0);
await t.read('right-up');
check('C turned: the button in the corner bottom-right as held', t.shows.length === 1 && t.shows[0][0] === 3 && t.shows[0][1] === 90,
    JSON.stringify(t.shows));
await t.read('right-up');
check('C the same reading again: shown once', t.shows.length === 1);
const [[ms]] = [...t.timers.values()];
check('C the timeout is SUGGEST_MS', ms === SUGGEST_MS, `${ms}`);
[...t.timers.values()][0][1]();
check('C the timeout fades it out', t.hides.at(-1) === true);
await t.read('normal');
check('C turned back: gone at once', t.hides.at(-1) === false);
await t.read('right-up');
t.hides.length = 0;
await t.read('undefined');
check('C laid flat: gone at once', t.hides.at(-1) === false);
await t.read('bottom-up');
check('C upside down: not shown', t.shows.length === 2);
t.part.destroy();

// ---- D ----
t = make();
await flush();
await t.read('left-up');
t.buttons[0].onTap();
await flush();
check('D a tap: one temporary ApplyMonitorsConfig', t.applied.length === 1 && t.applied[0][0] === 'ApplyMonitorsConfig' && t.applied[0][1][1] === 1,
    JSON.stringify(t.applied));
const [, , configs] = t.applied[0][1];
check('D to the way the phone is held, on the panel, with its mode', configs[0][3] === 1 && configs[0][5][0][0] === 'DSI-1' &&
    configs[0][5][0][1] === 'm0', JSON.stringify(configs));
check('D the serial of the state read is passed', t.applied[0][1][0] === 7);
check('D the button is gone', t.hides.at(-1) === false);
check('D the orientation lock stays on', t.touchscreen.get_boolean('orientation-lock') === true);
t.panel = 1;
t.conditions.change(true);
await flush();
check('D the panel turned: no button for the way it is held', t.shows.length === 1);
t.part.destroy();

// ---- E ----
t = make({key: false});
await flush();
check('E key off: nothing happens for any reading', t.watchers.length === 0 && t.shows.length === 0);
t.settings.set(KEY, true);
await flush();
await t.read('right-up');
check('E key turned on live: shows', t.shows.length === 1);
t.settings.set(KEY, false);
check('E key turned off while shown: gone, accelerometer let go', t.hides.at(-1) === false && t.live().length === 0);
t.part.destroy();

// ---- F ----
t = make();
await flush();
await t.read('right-up');
t.part.destroy();
check('F destroy lets go of the accelerometer', t.live().length === 0);
check('F and of the signals', t.settings.handlers.size === 0 && t.touchscreen.handlers.size === 0 && !t.conditions.cb);
check('F and of the timer', t.timers.size === 0);

console.log(failures === 0 ? 'TEST ALL PASSED' : `TEST ${failures} FAILED`);
imports.system.exit(failures === 0 ? 0 : 1);
