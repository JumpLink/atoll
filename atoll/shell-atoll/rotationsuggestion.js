// Android's rotation suggestion, in GNOME's look. The quick-settings tile stays GNOME's on/off "Auto Rotate"
// (org.gnome.settings-daemon.peripherals.touchscreen orientation-lock). With auto-rotate off (the lock on), a phone
// turned to another way shows a small round button (rotationbutton.js: St, Adwaita's icon-button and symbolic icon) in
// the corner that is bottom-right as the phone is held, for SUGGEST_MS, then it fades out. Turning back or laying the
// phone flat takes it away at once. A tap turns the panel that way with a temporary monitor config
// (org.gnome.Mutter.DisplayConfig.ApplyMonitorsConfig, method 1, as VibeOS's rotation.js turns it) and leaves the lock
// on: mutter turns a panel with the sensor only while the lock is off, so the panel stays where the tap put it.
// The "suggest-rotation" key (org.gnome.shell.extensions.atoll) turns the button off.
//
// The rules follow VibeOS's rotation.js (its "rotation suggestion" paragraph and _suggesting): it shows with the screen
// on and unlocked, in touch mode, on the phone's own panel alone, with an app in front, never for a phone upside down.
// The accelerometer (net.hadess.SensorProxy, on a connection of its own, so the shell's claim is not released with it)
// is claimed only while the button may show. All of that is `conditions` here, which extension.js builds from the shell.
//
// Not here, all of it VibeOS's rotation.js and out of scope for this part: keeping home upright, an app's orientation
// tag or desktop-file orientation, holding mutter's tracking (inhibit_tracking), making apps that open later follow the
// tapped way, a tablet, and the picture held still over a turn (turn.js).
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

export const SUGGEST_MS = 3000;
export const KEY = 'suggest-rotation';
const LOCK_KEY = 'orientation-lock';
export const STATE_TYPE = '(ua((ssss)a(siiddada{sv})a{sv})a(iiduba(ssss)a{sv})a{sv})';
const TEMPORARY = 1;                // MetaMonitorsConfigMethod
const SENSOR_BUS = 'net.hadess.SensorProxy';
const SENSOR_PATH = '/net/hadess/SensorProxy';
// iio-sensor-proxy's AccelerometerOrientation as the transform mutter gives the panel for it
const READINGS = new Map([['normal', 0], ['left-up', 1], ['bottom-up', 2], ['right-up', 3]]);

// the screen's corners, clockwise from its top left
export const TOP_LEFT = 0;
export const TOP_RIGHT = 1;
export const BOTTOM_RIGHT = 2;
export const BOTTOM_LEFT = 3;
// the button's distance from the phone's right edge and bottom, as it is held (logical px), Android's 8 dp and 28 dp
// rounded to GNOME's spacing
const FROM_RIGHT = 12;
const FROM_BOTTOM = 32;

// The button for a phone held for transform @reading's way while the panel is at @current: null if it is held as the
// panel is, lies flat (no reading), or is upside down; else {target, corner, angle}: the panel's transform to turn to,
// the screen's corner that is bottom-right as the phone is held, and the turn of the screen's content that gets there,
// degrees clockwise. @turns: VibeOS's turns.js (phoneTurn).
export function suggestionFor(current, reading, naturalLandscape, turns) {
    const target = READINGS.get(reading) ?? null;
    if (target === null || current === null || target === current)
        return null;
    if (turns.phoneTurn(target, naturalLandscape) === 2)
        return null;
    const turn = (target - current + 4) % 4;
    return {target, corner: (2 - turn + 4) % 4, angle: turn === 1 ? -90 : turn === 3 ? 90 : 180};
}

// The button's top left on @monitor ({x, y, width, height}) in @corner, for a button of @size
export function buttonPosition(corner, monitor, size) {
    const {x, y, width, height} = monitor;
    switch (corner) {
    case TOP_LEFT:
        return [x + FROM_RIGHT, y + FROM_BOTTOM];
    case TOP_RIGHT:
        return [x + width - FROM_BOTTOM - size, y + FROM_RIGHT];
    case BOTTOM_LEFT:
        return [x + FROM_BOTTOM, y + height - FROM_RIGHT - size];
    default:
        return [x + width - FROM_RIGHT - size, y + height - FROM_BOTTOM - size];
    }
}

// the single panel's current mode and transform from GetCurrentState's monitors and logical monitors, null if docked
// or without a current mode
export function panelState(monitors, logical) {
    if (logical.length !== 1)
        return null;
    const [, , scale, current, , specs] = logical[0];
    const connector = specs[0][0];
    const mode = monitors.find(([spec]) => spec[0] === connector)?.[1].find(m => m[6]['is-current']);
    return mode ? {scale, current, connector, mode, naturalLandscape: mode[1] > mode[2]} : null;
}

export function displayConfig(method, params, type = null) {
    return new Promise((resolve, reject) => Gio.DBus.session.call('org.gnome.Mutter.DisplayConfig',
        '/org/gnome/Mutter/DisplayConfig', 'org.gnome.Mutter.DisplayConfig', method, params,
        type ? new GLib.VariantType(type) : null, Gio.DBusCallFlags.NONE, -1, null, (bus, res) => {
            try {
                resolve(bus.call_finish(res));
            } catch (e) {
                reject(e);
            }
        }));
}

// The accelerometer's readings while the watch runs: ONREADING(reading) with each, the first as it is once claimed. The
// accelerometer is claimed on a system bus connection of the watch's own (iio-sensor-proxy keeps claims per
// connection); closing it releases the claim.
export class SensorWatch {
    constructor(onReading) {
        this._onReading = onReading;
        this._cancellable = new Gio.Cancellable();
        this._bus = null;
        this._open().catch(e => {
            if (!e.matches?.(Gio.IOErrorEnum, Gio.IOErrorEnum.CANCELLED))
                console.log(`Atoll: rotation suggestion: no accelerometer (${e.message})`);
        });
    }

    async _open() {
        const address = Gio.dbus_address_get_for_bus_sync(Gio.BusType.SYSTEM, this._cancellable);
        this._bus = await new Promise((resolve, reject) => Gio.DBusConnection.new_for_address(address,
            Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION, null,
            this._cancellable, (_o, res) => {
                try {
                    resolve(Gio.DBusConnection.new_for_address_finish(res));
                } catch (e) {
                    reject(e);
                }
            }));
        if (this._cancellable.is_cancelled()) {
            this._close();
            return;
        }
        this._bus.signal_subscribe(SENSOR_BUS, 'org.freedesktop.DBus.Properties', 'PropertiesChanged', SENSOR_PATH,
            SENSOR_BUS, Gio.DBusSignalFlags.NONE, (_c, _s, _p, _i, _n, params) => {
                const reading = params.deepUnpack()[1].AccelerometerOrientation;
                if (reading)
                    this._onReading?.(reading.deepUnpack());
            });
        await this._call('ClaimAccelerometer', SENSOR_BUS, null);
        if (this._cancellable.is_cancelled())
            return;
        // the property as it is once claimed (a reading from before the claim may be stale)
        const [value] = (await this._call('Get', 'org.freedesktop.DBus.Properties',
            new GLib.Variant('(ss)', [SENSOR_BUS, 'AccelerometerOrientation']))).deepUnpack();
        if (!this._cancellable.is_cancelled())
            this._onReading?.(value.deepUnpack());
    }

    _call(method, iface, params) {
        return new Promise((resolve, reject) => this._bus.call(SENSOR_BUS, SENSOR_PATH, iface, method, params, null,
            Gio.DBusCallFlags.NO_AUTO_START, -1, this._cancellable, (bus, res) => {
                try {
                    resolve(bus.call_finish(res));
                } catch (e) {
                    reject(e);
                }
            }));
    }

    _close() {
        this._bus?.close(null, null);
        this._bus = null;
    }

    stop() {
        this._onReading = null;
        this._cancellable.cancel();
        this._close();
    }
}

const GLIB_TIMERS = {
    add: (ms, fn) => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
        fn();
        return GLib.SOURCE_REMOVE;
    }),
    remove: id => GLib.source_remove(id),
};

export class RotationSuggestion {
    // Everything the shell gives is handed in, so that the decisions run outside it (tests/rotationsuggestion-test.js):
    //   turns        VibeOS's turns.js
    //   settings     shell@atoll's settings (get_boolean, connect, disconnect): the suggest-rotation key
    //   touchscreen  GNOME's touchscreen settings, or null (no schema: never suggests): the orientation-lock key
    //   conditions   {ok(): the screen on and unlocked, touch mode, the phone's own panel alone, an app in front;
    //                connect(callback): called when any of that may have changed, returns the way to disconnect}
    //   makeButton   (onTap) => {show(corner, angle), hide(fade), destroy()}
    //   watchSensor  (onReading) => {stop()}; displayConfig(method, params, type); timers {add(ms, fn), remove(id)}
    constructor({turns, settings, touchscreen, conditions, makeButton, watchSensor = r => new SensorWatch(r),
        displayConfig: config = displayConfig, timers = GLIB_TIMERS}) {
        this._turns = turns;
        this._settings = settings;
        this._touchscreen = touchscreen;
        this._conditions = conditions;
        this._makeButton = makeButton;
        this._watchSensor = watchSensor;
        this._displayConfig = config;
        this._timers = timers;
        this._button = null;
        this._watch = null;
        this._reading = null;
        this._panel = null;
        this._panelReads = 0;
        this._shown = null;             // what the button offers now: {target, corner, angle}
        this._offered = null;           // the transform last offered for this reading
        this._timeoutId = 0;
        this._ids = [
            [settings, settings.connect(`changed::${KEY}`, () => this._sync())],
        ];
        if (touchscreen)
            this._ids.push([touchscreen, touchscreen.connect(`changed::${LOCK_KEY}`, () => this._sync())]);
        this._disconnect = conditions.connect(() => this._sync());
        this._sync();
    }

    destroy() {
        this._disconnect?.();
        this._disconnect = null;
        for (const [object, id] of this._ids.splice(0))
            object.disconnect(id);
        this._stopWatch();
        this._button?.destroy();
        this._button = null;
    }

    // may it show: the key on, the user's orientation lock on (auto-rotate off), the shell's conditions
    _mayShow() {
        return this._settings.get_boolean(KEY) && !!this._touchscreen?.get_boolean(LOCK_KEY) && this._conditions.ok();
    }

    _sync() {
        const on = this._mayShow();
        if (on && !this._watch) {
            this._reading = null;
            this._offered = null;
            this._panel = null;
            this._watch = this._watchSensor(reading => this._onReading(reading));
        } else if (!on && this._watch) {
            this._stopWatch();
            return;
        }
        if (on)
            this._readPanel();
    }

    _stopWatch() {
        this._watch?.stop();
        this._watch = null;
        this._reading = null;
        this._panel = null;
        this._offered = null;
        this._panelReads++;
        this._hide(false);
    }

    _onReading(reading) {
        if (!this._watch)
            return;
        if (reading !== this._reading) {
            this._reading = reading;
            this._offered = null;
        }
        this._offer();
    }

    // the panel's transform now (the lock holds it: it changes as it is turned)
    async _readPanel() {
        const read = ++this._panelReads;
        try {
            const [, monitors, logical] = (await this._displayConfig('GetCurrentState', null, STATE_TYPE))
                .recursiveUnpack();
            if (read !== this._panelReads || !this._watch)
                return;
            this._panel = panelState(monitors, logical);
            this._offer();
        } catch (e) {
            console.error(`Atoll: reading the panel for the rotation suggestion: ${e}`);
        }
    }

    // the button for the phone as it is held now: none held as the panel is (turned back: gone at once), lying flat or
    // upside down; shown once for each new way it is held
    _offer() {
        if (!this._watch)
            return;
        const suggestion = this._panel ?
            suggestionFor(this._panel.current, this._reading, this._panel.naturalLandscape, this._turns) : null;
        if (!suggestion) {
            this._offered = null;
            this._hide(false);
            return;
        }
        if (this._offered === suggestion.target)
            return;
        this._offered = suggestion.target;
        this._shown = suggestion;
        this._button ??= this._makeButton(() => this._tapped());
        this._button.show(suggestion.corner, suggestion.angle);
        this._cancelTimeout();
        this._timeoutId = this._timers.add(SUGGEST_MS, () => {
            this._timeoutId = 0;
            this._shown = null;
            this._button?.hide(true);
        });
    }

    _hide(fade) {
        this._cancelTimeout();
        this._shown = null;
        this._button?.hide(fade);
    }

    _cancelTimeout() {
        if (this._timeoutId)
            this._timers.remove(this._timeoutId);
        this._timeoutId = 0;
    }

    // The button tapped: the panel turned the way the phone is held, at once; the orientation lock is not touched, and
    // holds the panel there
    async _tapped() {
        const shown = this._shown;
        this._hide(false);
        if (!shown)
            return;
        this._offered = shown.target;
        try {
            const [serial, monitors, logical] = (await this._displayConfig('GetCurrentState', null, STATE_TYPE))
                .recursiveUnpack();
            const panel = panelState(monitors, logical);
            if (!panel || panel.current === shown.target)
                return;
            await this._displayConfig('ApplyMonitorsConfig', new GLib.Variant('(uua(iiduba(ssa{sv}))a{sv})',
                [serial, TEMPORARY, [[0, 0, panel.scale, shown.target, true, [[panel.connector, panel.mode[0], {}]]]],
                    {}]));
        } catch (e) {
            console.error(`Atoll: turning the panel to the rotation suggestion: ${e}`);
        }
    }
}
