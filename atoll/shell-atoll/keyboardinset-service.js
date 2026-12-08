// The keyboard's area on the session bus: eu.jumplink.Atoll.KeyboardInset1, as Priel (JumpLink/priel, PR 7, ADR 0010)
// defines it. The introspection XML is Priel's data/eu.jumplink.Atoll.KeyboardInset1.xml without its comments;
// atoll/tests/keyboard-inset-service.sh compares the two, so the contract cannot drift unnoticed.
//
// This file imports nothing of GNOME Shell: the service and its bookkeeping run (and are tested) under plain gjs.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

export const BUS_NAME = 'eu.jumplink.Atoll';
export const OBJECT_PATH = '/eu/jumplink/Atoll/KeyboardInset';
export const INTERFACE = 'eu.jumplink.Atoll.KeyboardInset1';

export const XML = `<node>
  <interface name="${INTERFACE}">
    <property name="Height" type="u" access="read">
      <annotation name="org.freedesktop.DBus.Property.EmitsChangedSignal" value="true"/>
    </property>
    <signal name="Animation">
      <arg name="from" type="u"/>
      <arg name="to" type="u"/>
      <arg name="start_time" type="x"/>
      <arg name="duration" type="u"/>
      <arg name="curve" type="(dddd)"/>
    </signal>
    <method name="Register">
      <arg name="app_id" type="s" direction="in"/>
    </method>
    <method name="Unregister">
      <arg name="app_id" type="s" direction="in"/>
    </method>
  </interface>
</node>`;

// Clutter's EASE_OUT_QUAD (2t - t^2, the keyboard's way in) and EASE_IN_QUAD (t^2, its way out) as CSS cubic-béziers.
// Exact, not approximated: with x1 = 1/3 and x2 = 2/3 the bézier's x is linear in its parameter, and y's control points
// 2/3, 1 (and 0, 1/3) give the quadratic. The test evaluates both.
export const CURVE_OUT_QUAD = [1 / 3, 2 / 3, 2 / 3, 1];
export const CURVE_IN_QUAD = [1 / 3, 0, 2 / 3, 1 / 3];

// y for x = T of the CSS cubic-bézier (x1, y1, x2, y2) from (0, 0) to (1, 1)
export function bezierAt([x1, y1, x2, y2], t) {
    const at = (a, b, s) => 3 * (1 - s) ** 2 * s * a + 3 * (1 - s) * s ** 2 * b + s ** 3;
    let lo = 0;
    let hi = 1;
    for (let i = 0; i < 60; i++) {
        const mid = (lo + hi) / 2;
        if (at(x1, x2, mid) < t)
            lo = mid;
        else
            hi = mid;
    }
    return at(y1, y2, (lo + hi) / 2);
}

// Which app ids handle the keyboard themselves. Per bus connection and counted: each Register needs an Unregister,
// and everything a connection registered ends with the connection.
export class Registrations {
    constructor() {
        this._bySender = new Map();
    }

    // true if the sender had no registration before (the caller starts watching its name)
    register(sender, appId) {
        const first = !this._bySender.has(sender);
        const apps = this._bySender.get(sender) ?? new Map();
        apps.set(appId, (apps.get(appId) ?? 0) + 1);
        this._bySender.set(sender, apps);
        return first;
    }

    // an Unregister with no Register before it changes nothing
    unregister(sender, appId) {
        const apps = this._bySender.get(sender);
        const n = apps?.get(appId) ?? 0;
        if (n > 1)
            apps.set(appId, n - 1);
        else if (n === 1)
            apps.delete(appId);
        if (apps?.size === 0)
            this._bySender.delete(sender);
    }

    dropSender(sender) {
        return this._bySender.delete(sender);
    }

    has(appId) {
        for (const apps of this._bySender.values()) {
            if (apps.has(appId))
                return true;
        }
        return false;
    }
}

export class KeyboardInsetService {
    // onRegistrationsChanged: called after a Register, Unregister or a caller's end
    constructor(onRegistrationsChanged = () => {}) {
        this._changed = onRegistrationsChanged;
        this.registrations = new Registrations();
        this._height = 0;
        this._watches = new Map();
        this._ownerId = 0;
        this._impl = null;
    }

    get Height() {
        return this._height;
    }

    // onAcquired, if given, is called with the name owned
    start(connection = null) {
        const acquired = c => {
            this._impl = Gio.DBusExportedObject.wrapJSObject(XML, this);
            this._impl.export(c, OBJECT_PATH);
        };
        if (connection) {
            acquired(connection);
            return;
        }
        this._ownerId = Gio.bus_own_name(Gio.BusType.SESSION, BUS_NAME, Gio.BusNameOwnerFlags.NONE,
            acquired, null, null);
    }

    stop() {
        if (this._ownerId)
            Gio.bus_unown_name(this._ownerId);
        this._ownerId = 0;
        this._impl?.unexport();
        this._impl = null;
        for (const [, watch] of this._watches)
            Gio.bus_unwatch_name(watch);
        this._watches.clear();
    }

    // The keyboard moves from FROM to TO logical pixels from START_TIME (CLOCK_MONOTONIC, µs) for DURATION ms on
    // CURVE. The signal goes first, then Height changes, as the contract says.
    publish(from, to, startTime, duration, curve) {
        this._impl?.emit_signal('Animation',
            new GLib.Variant('(uuxu(dddd))', [from, to, startTime, duration, curve]));
        this._height = to;
        this._impl?.emit_property_changed('Height', new GLib.Variant('u', to));
    }

    RegisterAsync([appId], invocation) {
        const sender = invocation.get_sender();
        if (this.registrations.register(sender, appId)) {
            this._watches.set(sender, Gio.bus_watch_name_on_connection(invocation.get_connection(), sender,
                Gio.BusNameWatcherFlags.NONE, null, () => this._vanished(sender)));
        }
        invocation.return_value(new GLib.Variant('()', []));
        this._changed();
    }

    UnregisterAsync([appId], invocation) {
        this.registrations.unregister(invocation.get_sender(), appId);
        invocation.return_value(new GLib.Variant('()', []));
        this._changed();
    }

    _vanished(sender) {
        const watch = this._watches.get(sender);
        if (watch)
            Gio.bus_unwatch_name(watch);
        this._watches.delete(sender);
        if (this.registrations.dropSender(sender))
            this._changed();
    }
}
