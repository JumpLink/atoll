// "Stay Awake": a toggle in GNOME's quick settings that keeps the phone out of suspend, and that shows when an app or a
// service already keeps it out. The toggle and the top bar's icon are stayawaketoggle.js; this part decides.
//
// Who suspends an Atoll phone (journal of the 6T, 2026-12-11): gnome-settings-daemon alone. gsd-power after
// sleep-inactive-battery-timeout (300 s on battery), and gsd-media-keys at once when the power key is pressed
// (power-button-action 'suspend'). VibeOS's sleepd does not run on the 6T.
//
// Holding: the toggle takes a gnome-session inhibitor with the suspend flag, as a GtkApplication's
// gtk_application_inhibit() does. gsd-power then schedules no idle suspend, and gnome-session mirrors it to logind as a
// block-weak sleep inhibitor. gnome-session drops it when the shell's bus name goes, so a crashed shell keeps nothing.
// The power key is the other half: gsd-media-keys suspends with SD_LOGIND_SKIP_INHIBITORS and asks no session
// inhibitor, so while the phone is held awake the shell takes the key itself and locks (the screen saver going active
// has gsd-power blank the panel at once). On the lock screen a press does nothing then; gsd-power blanks the panel
// after its own short timeout.
//
// What counts as held awake: a gnome-session inhibitor with the suspend flag (an app; only-idle inhibitors such as a
// video's keep the screen on, not out of suspend), or a logind "block" inhibitor on sleep (a service: an install, an
// update). gnome-session's own block-weak mirror and the delay inhibitors (NetworkManager, ModemManager, gsd-power) do
// not. The toggle shows on only for the hold it took itself; what others hold is its subtitle, and the top bar's icon
// shows either. gnome-session says when its inhibitors change; logind does not, so its inhibitors are read again
// when the quick settings open.
//
// Not kept across sessions: a new session starts with the toggle off, as a forgotten toggle costs a night's battery.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

export const SUSPEND = 4;               // GsmInhibitorFlag: GSM_INHIBITOR_FLAG_SUSPEND
export const APP_ID = 'shell@atoll';
// the power key's xkb keycode on Wayland: the evdev KEY_POWER (116) + 8
export const POWER_KEYCODE = 124;

const SM = ['org.gnome.SessionManager', '/org/gnome/SessionManager', 'org.gnome.SessionManager'];

function call(bus, [name, path, iface], method, args, type) {
    return new Promise((resolve, reject) => bus.call(name, path, iface, method, args,
        type ? new GLib.VariantType(type) : null, Gio.DBusCallFlags.NONE, -1, null, (b, res) => {
            try {
                resolve(b.call_finish(res).deepUnpack());
            } catch (e) {
                reject(e);
            }
        }));
}

// gnome-session on the session bus
export const sessionManager = {
    async inhibit(reason) {
        const [cookie] = await call(Gio.DBus.session, SM, 'Inhibit',
            new GLib.Variant('(susu)', [APP_ID, 0, reason, SUSPEND]), '(u)');
        return cookie;
    },
    async uninhibit(cookie) {
        await call(Gio.DBus.session, SM, 'Uninhibit', new GLib.Variant('(u)', [cookie]), null);
    },
    // [{appId, reason, flags}]; an inhibitor gone between the list and its read is left out
    async inhibitors() {
        const [paths] = await call(Gio.DBus.session, SM, 'GetInhibitors', null, '(ao)');
        const one = async path => {
            const at = [SM[0], path, 'org.gnome.SessionManager.Inhibitor'];
            const [[appId], [reason], [flags]] = await Promise.all(['GetAppId', 'GetReason', 'GetFlags']
                .map(m => call(Gio.DBus.session, at, m, null, null)));
            return {appId, reason, flags};
        };
        return (await Promise.allSettled(paths.map(one))).filter(r => r.status === 'fulfilled').map(r => r.value);
    },
    // callback() whenever an inhibitor comes or goes; returns the disconnect
    watch(callback) {
        const id = Gio.DBus.session.signal_subscribe(SM[0], SM[2], null, SM[1], null, Gio.DBusSignalFlags.NONE,
            (_bus, _sender, _path, _iface, signal) => {
                if (signal === 'InhibitorAdded' || signal === 'InhibitorRemoved')
                    callback();
            });
        return () => Gio.DBus.session.signal_unsubscribe(id);
    },
};

// logind's inhibitors: [{what, who, why, mode}]
export async function logindInhibitors() {
    const [list] = await call(Gio.DBus.system, ['org.freedesktop.login1', '/org/freedesktop/login1',
        'org.freedesktop.login1.Manager'], 'ListInhibitors', null, '(a(ssssuu))');
    return list.map(([what, who, why, mode]) => ({what, who, why, mode}));
}

// The names of what holds the phone awake besides this part: apps by their name, services by logind's "who"
export function holders(sessionInhibitors, logind, appName = id => id) {
    const names = [];
    for (const {appId, flags} of sessionInhibitors) {
        if ((flags & SUSPEND) && appId !== APP_ID)
            names.push(appName(appId) || appId);
    }
    for (const {what, who, mode} of logind) {
        if (mode === 'block' && what.split(':').includes('sleep'))
            names.push(who);
    }
    return [...new Set(names.filter(n => n))];
}

export class StayAwake {
    // Everything the shell gives is handed in, so that the decisions run outside it (tests/stayawake-test.js):
    //   makeToggle   (onTap) => {setState({own, holders}), destroy()}
    //   onOpen       (callback) => disconnect: calls back whenever the quick settings open
    //   hookPowerKey (handler) => restore or null: handler() is called on each power key press and returns true when
    //                it took the press (gsd-media-keys then does not hear of it)
    //   isLocked     () => the lock screen is up
    //   lock         () => locks the screen (and the screen saver going active blanks it)
    //   session      sessionManager's shape; logind () => logindInhibitors()'s shape; appName (appId) => name
    constructor({makeToggle, onOpen, hookPowerKey, isLocked, lock, gettext = s => s, session = sessionManager,
        logind = logindInhibitors, appName = id => id}) {
        this._session = session;
        this._logind = logind;
        this._appName = appName;
        this._isLocked = isLocked;
        this._lock = lock;
        this._reason = gettext('Stay Awake is on');
        this._cookie = null;            // this part's inhibitor
        this._busy = false;
        this._destroyed = false;
        this._holders = [];
        this._generation = 0;
        this._toggle = makeToggle(() => this._tapped());
        this._unwatch = session.watch(() => this.refresh());
        this._disconnect = onOpen(() => this.refresh());
        this._restorePowerKey = hookPowerKey(() => this._powerKey());
        if (!this._restorePowerKey)
            console.error('Atoll: stay awake: the power key cannot be taken; it suspends even while held awake');
        this._show();
        this.refresh();
    }

    get own() {
        return this._cookie !== null;
    }

    get holders() {
        return this._holders;
    }

    get awake() {
        return this.own || this._holders.length > 0;
    }

    destroy() {
        this._destroyed = true;
        this._unwatch?.();
        this._disconnect?.();
        this._restorePowerKey?.();
        this._unwatch = this._disconnect = this._restorePowerKey = null;
        this._release();
        this._toggle?.destroy();
        this._toggle = null;
    }

    // reads who else holds the phone awake; a later read wins over an earlier one that answers after it
    async refresh() {
        const generation = ++this._generation;
        const [session, logind] = await Promise.allSettled([this._session.inhibitors(), this._logind()]);
        if (generation !== this._generation || this._destroyed)
            return;
        for (const r of [session, logind]) {
            if (r.status === 'rejected')
                console.error(`Atoll: stay awake: inhibitors not read: ${r.reason}`);
        }
        this._holders = holders(session.value ?? [], logind.value ?? [], this._appName);
        this._show();
    }

    _show() {
        this._toggle?.setState({own: this.own, holders: this._holders});
    }

    _release() {
        if (this._cookie === null)
            return;
        const cookie = this._cookie;
        this._cookie = null;
        this._session.uninhibit(cookie).catch(e => console.error(`Atoll: stay awake: not released: ${e}`));
    }

    async _tapped() {
        if (this._busy || this._destroyed)
            return;
        this._busy = true;
        if (this._cookie !== null) {
            this._release();
        } else {
            try {
                const cookie = await this._session.inhibit(this._reason);
                this._cookie = cookie;
                if (this._destroyed)
                    this._release();
            } catch (e) {
                console.error(`Atoll: stay awake: not held: ${e.message ?? e}`);
            }
        }
        this._busy = false;
        this._show();
        if (!this._destroyed)
            this.refresh();
    }

    // true: the press is this part's (the phone stays awake); false: gsd-media-keys suspends as before
    _powerKey() {
        if (!this.awake)
            return false;
        if (!this._isLocked())
            this._lock();
        return true;
    }
}
