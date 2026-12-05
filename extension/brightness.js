// The shell's brightness, four changes (2026-11-09, 12-05).
//
// Saving: the shell keeps each monitor's brightness under its EDID vendor, product and serial, and a DSI panel has no
// EDID. The three are null, a GVariant string cannot be, and every save threw ("Argument string may not be null" from
// BrightnessManager._setState): nothing was ever kept, and each start took the backlight as it found it. They are
// saved as '' and read back as null.
//
// The slider: the shell sets the backlight in proportion to it, and the S10e panel's light is in proportion to its
// level (AOR only), so every level comfortable indoors sat in the slider's first fifth. The backlight now follows the
// slider to the power GAMMA: the owner's night level, 14 of 255, at a fifth of the slider (their ask), the rest of it
// in steps up to the same full brightness as before.
//
// Auto: gsd-power's target is two thirds at whatever light there is when it starts or the slider moves, then follows
// the light's ratio to that, and the shell adds the slider to it as a +-0.5 bias: auto sat bright in a dark room, and
// the slider at its start did not darken it. Now auto moves the slider itself, as on Android: to a level per decade of
// lux, plus however far the owner last dragged it from there. gsd-power's targets only say when auto is on (the
// setting, the screen on, its sensor claimed), and the shell stays in its manual mode.
//
// A monitor change (another scale, a turn, a display plugged in or out): mutter makes every monitor's backlight
// again, and the shell its scales, from the levels saved. Those it saved only when its own slider moved: a level set
// any other way (Settings' slider, through mutter) was followed and never saved, and at the next change the saved
// one came back, however old. On the Tab S5e (owner, 12-05: "if I change screen scale, brightness drops to zero")
// a scale change put the backlight at 5 of 255, the level adaptive brightness had saved at 0 lux in November. Now a
// monitor there before a change keeps the level it had, every level is saved whatever set it, and the backlight read
// at its bottom is never kept: not saved, not put back at a change, and undone when it comes just after one (a panel
// coming back up). The backlight is never set to 0: the darkest step is 1, as in Settings.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

const GAMMA = 1.9;              // a fifth of the slider is 14 of 255 on the S10e (the owner's night level, 11-09)
const LUX_ZERO = 0.105;         // the slider at 0 lux; at 2 lux, the S10e's reading in a dark room, a fifth
const LUX_DECADE = 0.2;         // the slider per tenfold of lux: full at 30000 lux, daylight
const LUX_HYSTERESIS = 0.02;    // a quarter more or less light is not followed
const EASE_TICK_MS = 50;
const EASE_UP_S = 1;            // time constants: brighter quickly, darker slowly, as on Android
const EASE_DOWN_S = 3;
const EASE_DONE = 0.002;
const BOTTOM = 0.001;           // a level at the bottom of the slider: the backlight at its minimum
const SETTLE_US = 2000000;      // after a monitor change: a backlight read at its bottom is the panel coming up

const SENSOR_BUS = 'net.hadess.SensorProxy';
const SENSOR_PATH = '/net/hadess/SensorProxy';
const ID_KEYS = ['_vendor', '_product', '_serial', '_colorMode', '_connector'];

// a logical monitor's panel, as the levels kept through a monitor change know it: its connector and EDID (if any)
function monitorKey(logicalMonitor) {
    const m = logicalMonitor.get_monitors()[0];
    return [m.get_connector(), m.get_vendor(), m.get_product(), m.get_serial()].map(s => s ?? '').join('|');
}

// the same of a saved level's MonitorId
const idKey = id => [id._connector, id._vendor, id._product, id._serial].map(s => s ?? '').join('|');

export class Brightness {
    constructor() {
        this._manager = Main.brightnessManager;
        this._cancellable = new Gio.Cancellable();
        this._levels = new Map();       // monitorKey -> the level it has (kept through a monitor change)
        this._changedAt = 0;            // the last monitor change, monotonic us
        this._restoreIds = new Set();
        this._fixSaving();
        this._keepLevels();
        this._patchScales();
        this._trackScales();
        this._initAuto();
        // the shell made its scales again (a monitor change)
        this._manager.connectObject('changed', () => {
            this._changedAt = GLib.get_monotonic_time();
            this._patchScales();
            this._trackScales();
            this._connectScale();
        }, this);
    }

    // --- saving

    _fixSaving() {
        const getState = this._manager._getState;
        this._manager._getState = function () {
            const states = getState.call(this);
            for (const {id} of states) {
                for (const key of ID_KEYS) {
                    if (id[key] === '')
                        id[key] = null;
                }
            }
            return states;
        };
        // a backlight read at its bottom is never saved: the level kept for that panel instead (_levelChanged)
        const levels = this._levels;
        this._manager._setState = function (values) {
            global.set_persistent_state('brightnesses', new GLib.Variant('a(sssssd)',
                [...values].map(({id, brightness}) => {
                    const kept = levels.get(idKey(id));
                    return [...id.toTuple().map(s => s ?? ''), brightness <= BOTTOM && kept > BOTTOM ? kept
                        : brightness];
                })));
        };
    }

    // --- the level kept through a monitor change

    // The shell makes each monitor's scale again from the saved levels (BrightnessManager._monitorsChanged): a
    // monitor there before takes the level it had instead
    _keepLevels() {
        const manager = this._manager;
        const lookup = manager._getSavedBrightnesses;
        manager._getSavedBrightnesses = monitors => {
            const levels = lookup.call(manager, monitors);
            for (const monitor of monitors) {
                const level = this._levels.get(monitorKey(monitor));
                if (level !== undefined)
                    levels.set(monitor, level);
            }
            return levels;
        };
    }

    // each scale's level from now on, whatever sets it
    _trackScales() {
        for (const scale of this._manager._monitorScales.values()) {
            if (scale._vibeosTracked)
                continue;
            scale._vibeosTracked = true;
            const key = monitorKey(scale.monitor);
            if (scale.value > BOTTOM || !this._levels.has(key))
                this._levels.set(key, scale.value);
            scale.connectObject('notify::value', () => this._levelChanged(scale, key), this);
        }
    }

    _levelChanged(scale, key) {
        const value = scale.value;
        const before = this._levels.get(key);
        // the backlight read at its bottom (the scale follows it, syncWithBacklight): never kept, and just after a
        // monitor change the level before put back, as that is the panel coming back up
        if (scale._vibeosReading && value <= BOTTOM) {
            if (before > BOTTOM && GLib.get_monotonic_time() - this._changedAt < SETTLE_US) {
                console.log(`vibeos: brightness: ${key.split('|')[0]} read at its bottom just after a monitor ` +
                    `change: ${before.toFixed(3)} put back`);
                this._putBack(scale, before);
            }
            return;
        }
        this._levels.set(key, value);
        // saved, whatever set it: the shell saves its own slider's moves only
        this._manager._saveBrightnesses();
    }

    // outside the shell's sync, which ignores a scale moved while it runs
    _putBack(scale, level) {
        const id = GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
            this._restoreIds.delete(id);
            if (this._manager._monitorScales.get(scale.monitor) === scale && scale.value <= BOTTOM)
                scale.value = level;
            return GLib.SOURCE_REMOVE;
        });
        this._restoreIds.add(id);
    }

    // --- the slider's curve

    // MonitorBrightnessScale is not exported: its prototype is reached through a scale, once there is one
    _patchScales() {
        const [first] = this._manager._monitorScales.values();
        if (!first || this._scaleProto)
            return;
        const proto = this._scaleProto = Object.getPrototypeOf(first);
        this._scaleMethods = {
            _setRelativeBrightness: proto._setRelativeBrightness,
            _getRelativeBrightness: proto._getRelativeBrightness,
            syncWithBacklight: proto.syncWithBacklight,
        };
        // never 0: a backlight whose range starts at 0 (mutter's for one of fewer than 100 steps) would go dark
        proto._setRelativeBrightness = function (backlight, brightness) {
            const {brightnessMin: min, brightnessMax: max} = backlight;
            backlight.brightness = Math.max(Math.round(min + (max - min) * Math.clamp(brightness, 0, 1) ** GAMMA),
                min, Math.min(1, max));
        };
        // the scale following its backlight (a level read, not set): _levelChanged tells the two apart
        const syncWithBacklight = proto.syncWithBacklight;
        proto.syncWithBacklight = function () {
            this._vibeosReading = true;
            try {
                return syncWithBacklight.call(this);
            } finally {
                this._vibeosReading = false;
            }
        };
        proto._getRelativeBrightness = function (backlight) {
            const {brightness, brightnessMin: min, brightnessMax: max} = backlight;
            return Math.clamp((brightness - min) / (max - min), 0, 1) ** (1 / GAMMA);
        };
        // the scales took their values before: what was saved (the shell's own lookup missed it, see above), or the
        // backlight as it is, on the curve
        for (const scale of this._manager._monitorScales.values()) {
            const saved = this._manager._getSavedBrightnesses([scale.monitor]).get(scale.monitor);
            if (saved >= 0) {
                scale.value = saved;
            } else {
                scale._currentBacklightBrightness = -1;
                scale.syncWithBacklight();
            }
        }
    }

    _unpatchScales() {
        if (!this._scaleProto)
            return;
        Object.assign(this._scaleProto, this._scaleMethods);
        this._scaleProto = null;
        // the backlight stays where it is, the scales go back to the shell's straight line
        for (const scale of this._manager._monitorScales.values()) {
            scale._currentBacklightBrightness = -1;
            scale.syncWithBacklight();
        }
    }

    // --- auto

    _initAuto() {
        this._active = false;
        this._gsdTarget = this._manager._abTarget;
        this._luxGoal = -1;          // the slider for the light, -1 until a reading
        this._offset = 0;            // the owner's drag from it
        this._target = -1;           // where the slider is easing to
        this._setting = false;
        this._easeId = 0;

        // a new choice of auto starts it from its curve
        this._fromCurve = false;
        this._power = new Gio.Settings({schema_id: 'org.gnome.settings-daemon.plugins.power'});
        this._power.connectObject('changed::ambient-enabled', () => {
            this._offset = 0;
            this._fromCurve = true;
        }, this);

        const target = Object.getOwnPropertyDescriptor(Object.getPrototypeOf(this._manager), 'autoBrightnessTarget');
        this._setShellTarget = v => {
            if (this._manager._abTarget !== v)
                target.set.call(this._manager, v);
        };
        // gsd-power's D-Bus call lands here (ShellDBus.SetAutoBrightnessTarget)
        Object.defineProperty(this._manager, 'autoBrightnessTarget', {
            configurable: true,
            get: () => this._gsdTarget,
            set: v => {
                this._gsdTarget = v;
                this._update();
            },
        });
        this._connectScale();

        // gsd-power claims the light sensor while auto is on; iio-sensor-proxy's property changes reach every listener
        Gio.DBusProxy.new_for_bus(Gio.BusType.SYSTEM, Gio.DBusProxyFlags.DO_NOT_AUTO_START, null, SENSOR_BUS,
            SENSOR_PATH, SENSOR_BUS, this._cancellable, (o, res) => {
                try {
                    this._sensor = Gio.DBusProxy.new_for_bus_finish(res);
                } catch (e) {
                    if (!e.matches(Gio.IOErrorEnum, Gio.IOErrorEnum.CANCELLED))
                        console.warn(`vibeos: brightness: ${e.message}`);
                    return;
                }
                this._sensor.connectObject(
                    'g-properties-changed', (proxy, changed) => {
                        const lux = changed.lookup_value('LightLevel', null);
                        if (lux)
                            this._onLux(lux.unpack());
                        if (changed.lookup_value('LightLevelUnit', null))
                            this._update();
                    },
                    'notify::g-name-owner', () => this._update(), this);
                this._update();
            });
    }

    _connectScale() {
        const scale = this._manager.globalScale;
        if (scale === this._scale)
            return;
        this._scale?.disconnectObject(this);
        this._scale = scale;
        scale?.connectObject('notify::value', () => this._onScale(), this);
    }

    // lux from the sensor, else the shell's own auto brightness on gsd-power's target
    get _luxSensor() {
        return this._sensor?.g_name_owner !== null && this._sensor?.get_cached_property('LightLevelUnit')
            ?.unpack() === 'lux';
    }

    _update() {
        const usable = this._luxSensor;
        this._setShellTarget(usable ? -1 : this._gsdTarget);
        const active = usable && this._gsdTarget >= 0;
        if (active === this._active)
            return;
        this._active = active;
        this._luxGoal = -1;
        this._stopEase();
        if (active) {
            const lux = this._sensor.get_cached_property('LightLevel')?.unpack();
            if (lux !== undefined)
                this._onLux(lux);
        }
    }

    _onLux(lux) {
        if (!this._active)
            return;
        const goal = Math.clamp(LUX_ZERO + LUX_DECADE * Math.log10(1 + Math.max(lux, 0)), 0, 1);
        // The first reading since the screen came on (or the shell started) leaves the brightness as it was when
        // the screen went off, or as it was saved (owner, 11-20): auto keeps that distance from its curve and follows
        // the light from there. Only turning auto on starts it from the curve, at once.
        if (this._luxGoal < 0) {
            this._luxGoal = goal;
            if (this._fromCurve || !this._scale) {
                this._fromCurve = false;
                this._easeTo(Math.clamp(goal + this._offset, 0, 1), true);
            } else {
                this._offset = this._scale.value - goal;
            }
            return;
        }
        if (Math.abs(goal - this._luxGoal) < LUX_HYSTERESIS)
            return;
        // the light changing: eased
        this._luxGoal = goal;
        this._easeTo(Math.clamp(goal + this._offset, 0, 1), false);
    }

    // the owner moved the slider (or something set the backlight): auto keeps that distance from its curve
    _onScale() {
        if (this._setting || !this._active || this._luxGoal < 0)
            return;
        this._stopEase();
        this._offset = this._scale.value - this._luxGoal;
    }

    _setScale(v) {
        this._setting = true;
        this._scale.value = v;
        this._setting = false;
    }

    _easeTo(target, now) {
        this._target = target;
        if (!this._scale)
            return;
        if (now) {
            this._stopEase();
            this._setScale(target);
            return;
        }
        if (this._easeId)
            return;
        let last = GLib.get_monotonic_time();
        this._easeId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, EASE_TICK_MS, () => {
            const time = GLib.get_monotonic_time();
            const value = this._scale?.value;
            if (value === undefined) {
                this._easeId = 0;
                return GLib.SOURCE_REMOVE;
            }
            const tau = this._target > value ? EASE_UP_S : EASE_DOWN_S;
            let next = value + (this._target - value) * (1 - Math.exp(-(time - last) / 1e6 / tau));
            last = time;
            if (Math.abs(this._target - next) < EASE_DONE)
                next = this._target;
            this._setScale(next);
            if (next !== this._target)
                return GLib.SOURCE_CONTINUE;
            this._easeId = 0;
            return GLib.SOURCE_REMOVE;
        });
    }

    _stopEase() {
        if (this._easeId)
            GLib.source_remove(this._easeId);
        this._easeId = 0;
    }

    destroy() {
        this._cancellable.cancel();
        this._stopEase();
        for (const id of this._restoreIds)
            GLib.source_remove(id);
        this._restoreIds.clear();
        for (const scale of this._manager._monitorScales.values()) {
            scale.disconnectObject(this);
            delete scale._vibeosTracked;
        }
        delete this._manager._getSavedBrightnesses;
        this._manager.disconnectObject(this);
        this._scale?.disconnectObject(this);
        this._sensor?.disconnectObject(this);
        this._power.disconnectObject(this);
        delete this._manager.autoBrightnessTarget;
        // the shell's own auto brightness again, from gsd-power's last target
        this._manager.autoBrightnessTarget = this._gsdTarget;
        this._unpatchScales();
        delete this._manager._getState;
        delete this._manager._setState;
    }
}
