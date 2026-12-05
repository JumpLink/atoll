// The idle inhibitors that keep the screen on (power.js's screen timeout), by the owner's rule (11-27): background
// apps never drain. An app's inhibitor counts only while one of its windows has the focus: a game left holding an
// inhibitor behind another app, or behind home, no longer keeps the screen on, and counts again once it is in front.
// Counted wherever the app is: an app whose media is playing (its MPRIS player says Playing: a film or music behind
// another app), the Phone (a call), Navi (it inhibits only while a route is driven) and the shell's own (docked: a
// TV in use, which has no screen timeout anyway). An inhibitor whose app the shell does not know counts, as before.
//
// The inhibitors are gnome-session's with the idle flag: GTK's and the portal's carry the app's id, and those of
// org.freedesktop.ScreenSaver, which the shell serves itself (serveScreenSaver) in place of GNOME's proxy
// (gsd-screensaver-proxy: session/, its unit skipped while this file is installed). It forwards each Inhibit to
// gnome-session as GNOME's proxy did, but in the name of the app the caller runs in (its systemd scope,
// app-gnome-<id>-<pid>.scope; else the window tracker's app for its PID, also once its window comes up after it
// asked) instead of the name the caller gives, which a game engine makes up.
//
// GTK 4's idle inhibitor (gtk_application_inhibit, the Video Player's) is a Wayland one: mutter holds it with
// org.freedesktop.ScreenSaver's Inhibit, as "mutter", while the window is not covered (meta-wayland-idle-inhibit.c,
// "effectively obscured"), and lets it go as soon as another app's window covers it. It has no app here and counts,
// as before: mutter's own rule keeps it to the app in front.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Shell from 'gi://Shell';

import * as Signals from 'resource:///org/gnome/shell/misc/signals.js';

// gnome-session's inhibitor flag for idle
const INHIBIT_IDLE = 8;
// counted wherever the app is: the shell's own, the Phone and its in-call window, Navi
const ALWAYS = new Set(['org.gnome.Shell', 'vibeos.Dialer', 'vibeos.Dialer.InCall', 'vibeos.Navi']);
const MPRIS_PREFIX = 'org.mpris.MediaPlayer2.';
const SM = ['org.gnome.SessionManager', '/org/gnome/SessionManager', 'org.gnome.SessionManager'];

// an app's id without ".desktop"
const bare = id => id.replace(/\.desktop$/, '');

// the id of the app NAME names (a desktop id, with or without ".desktop", a GApplication's id, a window class), or
// null when it names none the shell knows
export function appIdOf(name) {
    if (!name)
        return null;
    const system = Shell.AppSystem.get_default();
    const app = system.lookup_app(name.endsWith('.desktop') ? name : `${name}.desktop`) ??
        system.lookup_startup_wmclass(name) ?? system.lookup_desktop_wmclass(name);
    return app ? bare(app.get_id()) : null;
}

// a process's control groups (/proc/PID/cgroup's text, '' when it is gone); the tests' own in the tests
export const cgroups = {
    of(pid) {
        try {
            return new TextDecoder().decode(GLib.file_get_contents(`/proc/${pid}/cgroup`)[1]);
        } catch {
            return '';
        }
    },
};

// the app process PID runs in: the systemd scope GNOME Shell starts an app in (app-gnome-<id>-<pid>.scope; a
// Flatpak's app-flatpak-<id>-<n>.scope; systemd writes a "-" of the id as \x2d), with its children; else the window
// tracker's app for PID (its own windows); null for none
export function appIdOfPid(pid) {
    const text = pid > 0 ? cgroups.of(pid) : '';
    const scope = text.match(/\/app-(?:gnome|flatpak)-([^-/\n]+)-[0-9]+\.scope$/m);
    if (scope) {
        const id = scope[1].replace(/\\x([0-9a-fA-F]{2})/g, (_, hex) => String.fromCharCode(parseInt(hex, 16)));
        return appIdOf(id) ?? id;
    }
    const app = pid > 0 ? Shell.WindowTracker.get_default().get_app_from_pid(pid) : null;
    return app ? bare(app.get_id()) : null;
}

function call(bus, name, path, iface, method, params, replyType) {
    return new Promise((resolve, reject) => bus.call(name, path, iface, method, params,
        replyType ? new GLib.VariantType(replyType) : null, Gio.DBusCallFlags.NONE, 5000, null, (o, res) => {
            try {
                resolve(o.call_finish(res).recursiveUnpack());
            } catch (e) {
                reject(e);
            }
        }));
}

async function callerPid(bus, sender) {
    const [pid] = await call(bus, 'org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus',
        'GetConnectionUnixProcessID', new GLib.Variant('(s)', [sender]), '(u)');
    return pid;
}

// ---- org.freedesktop.ScreenSaver, for the shell's life ------------------------------------------------------------

const SCREENSAVER_XML = `<node><interface name="org.freedesktop.ScreenSaver">
  <method name="Inhibit"><arg name="application_name" type="s" direction="in"/>
    <arg name="reason_for_inhibit" type="s" direction="in"/><arg name="cookie" type="u" direction="out"/></method>
  <method name="UnInhibit"><arg name="cookie" type="u" direction="in"/></method>
  <method name="GetActive"><arg type="b" direction="out"/></method>
  <method name="GetActiveTime"><arg type="u" direction="out"/></method>
</interface></node>`;

// Inhibit and UnInhibit, as GNOME's proxy has them: a cookie of its own for each Inhibit, gnome-session's inhibitor
// behind it, let go on UnInhibit or when the caller leaves the bus (a game that quits or dies); GetActive and
// GetActiveTime not supported, as there
export class ScreenSaverService {
    // @bus: the session bus; @sessionManager: [name, path, interface] of gnome-session (a stand-in's in the tests)
    constructor(bus = Gio.DBus.session, sessionManager = SM) {
        this._bus = bus;
        this._sm = sessionManager;
        this._next = 0;
        // cookie: {sender, session (gnome-session's cookie, 0 till it answers), gone, app, pid, name, reason}
        this._cookies = new Map();
        this._watches = new Map();      // sender: its watch, while it has a cookie
        this._objects = ['/org/freedesktop/ScreenSaver', '/ScreenSaver'].map(path => {
            const object = Gio.DBusExportedObject.wrapJSObject(SCREENSAVER_XML, this);
            object.export(bus, path);
            return object;
        });
    }

    own() {
        this._nameId = Gio.bus_own_name_on_connection(this._bus, 'org.freedesktop.ScreenSaver',
            Gio.BusNameOwnerFlags.ALLOW_REPLACEMENT | Gio.BusNameOwnerFlags.REPLACE, null,
            () => log('vibeos: org.freedesktop.ScreenSaver is another\'s: its inhibitors are not the shell\'s to sort'));
    }

    // the cookies held now: [{cookie, sender, session}]
    get held() {
        return [...this._cookies].filter(([, c]) => !c.gone).map(([cookie, c]) => ({cookie, ...c}));
    }

    async InhibitAsync([name, reason], invocation) {
        const sender = invocation.get_sender();
        const entry = {sender, session: 0, gone: false, app: null, pid: 0, name, reason};
        const cookie = ++this._next;
        this._cookies.set(cookie, entry);
        this._watch(sender);
        try {
            let pid = 0;
            try {
                pid = await callerPid(this._bus, sender);
            } catch (e) {
                logError(e, 'vibeos: the process behind an idle inhibitor');
            }
            entry.pid = pid;
            entry.app = appIdOfPid(pid);
            // (followed from now: a window that comes up while gnome-session answers is not missed)
            if (!entry.app && pid > 0)
                this._followTracker();
            const [session] = await call(this._bus, ...this._sm, 'Inhibit',
                new GLib.Variant('(susu)', [entry.app ?? name, 0, reason, INHIBIT_IDLE]), '(u)');
            entry.session = session;
            log(`vibeos: idle inhibitor ${cookie} for ${entry.app ?? `"${name}" (no app)`}: ${reason}`);
            if (entry.gone)
                this._release(cookie);
            else if (!entry.app && pid > 0)
                this._attribute();
            invocation.return_value(new GLib.Variant('(u)', [cookie]));
        } catch (e) {
            this._cookies.delete(cookie);
            this._unwatchIfDone(sender);
            invocation.return_dbus_error('org.freedesktop.DBus.Error.Failed', `Inhibit: ${e.message}`);
        }
    }

    UnInhibitAsync([cookie], invocation) {
        const entry = this._cookies.get(cookie);
        if (!entry || entry.sender !== invocation.get_sender()) {
            invocation.return_dbus_error('org.freedesktop.DBus.Error.InvalidArgs', `no inhibitor ${cookie} of yours`);
            return;
        }
        this._release(cookie);
        invocation.return_value(null);
    }

    GetActiveAsync(params, invocation) {
        invocation.return_dbus_error('org.freedesktop.DBus.Error.NotSupported', 'This method is not implemented');
    }

    GetActiveTimeAsync(params, invocation) {
        invocation.return_dbus_error('org.freedesktop.DBus.Error.NotSupported', 'This method is not implemented');
    }

    // An inhibitor of no app yet: a game asks as it starts, before its window is up, and the window tracker knows a
    // PID's app only by its windows. Each time the tracker's windows change, it is asked again in the app's name once
    // there is one (the new inhibitor first, then the old one let go: never a moment with neither).
    _followTracker() {
        if (this._trackerId)
            return;
        this._tracker = Shell.WindowTracker.get_default();
        this._trackerId = this._tracker.connect('tracked-windows-changed', () => this._attribute());
    }

    async _attribute() {
        const waiting = [...this._cookies].filter(([, e]) => !e.app && !e.gone && e.pid > 0 && e.session);
        if (!waiting.length) {
            if ([...this._cookies.values()].every(e => e.app || e.gone || e.pid <= 0)) {
                this._tracker.disconnect(this._trackerId);
                this._trackerId = 0;
            }
            return;
        }
        for (const [cookie, entry] of waiting) {
            const app = appIdOfPid(entry.pid);
            if (!app || entry.moving)
                continue;
            entry.moving = true;
            try {
                const [session] = await call(this._bus, ...this._sm, 'Inhibit',
                    new GLib.Variant('(susu)', [app, 0, entry.reason, INHIBIT_IDLE]), '(u)');
                if (entry.gone) {
                    // let go while it was asked again (_release has let the old one go)
                    call(this._bus, ...this._sm, 'Uninhibit', new GLib.Variant('(u)', [session]), null)
                        .catch(e => logError(e, 'vibeos: letting an idle inhibitor go'));
                    continue;
                }
                const old = entry.session;
                entry.session = session;
                entry.app = app;
                call(this._bus, ...this._sm, 'Uninhibit', new GLib.Variant('(u)', [old]), null)
                    .catch(e => logError(e, 'vibeos: letting an idle inhibitor go'));
                log(`vibeos: idle inhibitor ${cookie} ("${entry.name}") is ${app}'s`);
            } catch (e) {
                logError(e, 'vibeos: an idle inhibitor in its app\'s name');
            } finally {
                entry.moving = false;
            }
        }
    }

    // gnome-session's inhibitor let go (once it has one: else as soon as it answers)
    _release(cookie) {
        const entry = this._cookies.get(cookie);
        if (!entry)
            return;
        entry.gone = true;
        if (!entry.session)
            return;
        this._cookies.delete(cookie);
        call(this._bus, ...this._sm, 'Uninhibit', new GLib.Variant('(u)', [entry.session]), null)
            .catch(e => logError(e, 'vibeos: letting an idle inhibitor go'));
        this._unwatchIfDone(entry.sender);
    }

    _watch(sender) {
        if (this._watches.has(sender))
            return;
        this._watches.set(sender, Gio.bus_watch_name_on_connection(this._bus, sender, Gio.BusNameWatcherFlags.NONE,
            null, () => {
                for (const [cookie, entry] of [...this._cookies])
                    if (entry.sender === sender)
                        this._release(cookie);
            }));
    }

    _unwatchIfDone(sender) {
        if ([...this._cookies.values()].some(c => c.sender === sender))
            return;
        const id = this._watches.get(sender);
        if (id)
            Gio.bus_unwatch_name(id);
        this._watches.delete(sender);
    }
}

let served = null;

// org.freedesktop.ScreenSaver from the first call to the end of the shell: a disable and enable of the extension
// keeps it, and the cookies apps hold with it
export function serveScreenSaver() {
    if (!served) {
        served = new ScreenSaverService();
        served.own();
    }
    return served;
}

// ---- the rule -----------------------------------------------------------------------------------------------------

// gnome-session's idle inhibitors and whether one counts now: `inhibited`, 'changed' when it changes
export class IdleInhibitors extends Signals.EventEmitter {
    // @bus, @sessionManager: as ScreenSaverService's
    constructor(bus = Gio.DBus.session, sessionManager = SM) {
        super();
        this._bus = bus;
        this._sm = sessionManager;
        this.inhibited = false;
        this._inhibitors = new Map();   // gnome-session's object path: {app (its app id as given), flags}
        this._reads = 0;
        this._players = new Map();      // an MPRIS bus name: {app, playing, proxy}
        this._destroyed = false;
        this._smSignal = bus.signal_subscribe(sessionManager[0], sessionManager[2], null, sessionManager[1], null,
            Gio.DBusSignalFlags.NONE, (c, sender, path, iface, signal) => {
                if (signal === 'InhibitorAdded' || signal === 'InhibitorRemoved')
                    this._read();
            });
        // gnome-session coming back, and the media players coming and going: the bus's NameOwnerChanged for those
        // names only
        const owners = (arg0, flags, onChange) => bus.signal_subscribe('org.freedesktop.DBus', 'org.freedesktop.DBus',
            'NameOwnerChanged', '/org/freedesktop/DBus', arg0, flags, (c, sender, path, iface, signal, params) => {
                const [name, , owner] = params.deepUnpack();
                onChange(name, owner);
            });
        this._ownerSignals = [
            owners(sessionManager[0], Gio.DBusSignalFlags.NONE, () => this._read()),
            owners(MPRIS_PREFIX.slice(0, -1), Gio.DBusSignalFlags.MATCH_ARG0_NAMESPACE,
                (name, owner) => this._player(name, owner)),
        ];
        global.display.connectObject('notify::focus-window', () => this._sync(), this);
        this._read();
        this._listPlayers();
    }

    // why the screen stays on, for the journal: the inhibitors' apps and whether each counts
    describe() {
        return [...this._inhibitors.values()].filter(i => i.flags & INHIBIT_IDLE)
            .map(i => `${i.app || '?'}${this._counts(i.app) ? '' : ' (in the background: ignored)'}`).join(', ');
    }

    async _read() {
        const read = ++this._reads;
        try {
            const [paths] = await call(this._bus, ...this._sm, 'GetInhibitors', null, '(ao)');
            const inhibitors = new Map();
            await Promise.all(paths.map(async path => {
                const iface = `${this._sm[2]}.Inhibitor`;
                const [[app], [flags]] = await Promise.all([
                    call(this._bus, this._sm[0], path, iface, 'GetAppId', null, '(s)'),
                    call(this._bus, this._sm[0], path, iface, 'GetFlags', null, '(u)')]);
                inhibitors.set(path, {app, flags});
            }));
            if (read !== this._reads || this._destroyed)
                return;
            this._inhibitors = inhibitors;
        } catch (e) {
            if (read !== this._reads || this._destroyed)
                return;
            // gnome-session not there, or an inhibitor gone meanwhile (read again on its InhibitorRemoved)
            if (!e.matches?.(Gio.DBusError, Gio.DBusError.UNKNOWN_METHOD))
                logError(e, 'vibeos: idle inhibitors');
            return;
        }
        this._sync();
    }

    // INHIBITOR's app (its id as gnome-session has it) keeps the screen on now
    _counts(given) {
        if (ALWAYS.has(given))
            return true;
        const id = appIdOf(given);
        if (id === null)
            return true;                // no app the shell knows: as before
        if (ALWAYS.has(id))
            return true;
        if ([...this._players.values()].some(p => p.playing && this._playerApp(p) === id))
            return true;
        const focus = global.display.focus_window;
        const app = focus ? Shell.WindowTracker.get_default().get_window_app(focus) : null;
        return !!app && bare(app.get_id()) === id;
    }

    _sync() {
        if (this._destroyed)
            return;
        const inhibited = [...this._inhibitors.values()].some(i => (i.flags & INHIBIT_IDLE) && this._counts(i.app));
        if (inhibited === this.inhibited)
            return;
        this.inhibited = inhibited;
        log(`vibeos: idle inhibitors: ${inhibited ? 'the screen stays on' : 'none in front'} (${this.describe()})`);
        this.emit('changed');
    }

    // ---- MPRIS players: which apps play now

    async _listPlayers() {
        try {
            const [names] = await call(this._bus, 'org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus',
                'ListNames', null, '(as)');
            for (const name of names.filter(n => n.startsWith(MPRIS_PREFIX)))
                this._player(name, name);
        } catch (e) {
            logError(e, 'vibeos: media players');
        }
    }

    async _player(name, owner) {
        this._dropPlayer(name);
        if (!owner) {
            this._sync();
            return;
        }
        const player = {app: null, entry: null, pid: 0, playing: false, proxy: null, changedId: 0};
        this._players.set(name, player);
        try {
            const [entry] = await call(this._bus, name, '/org/mpris/MediaPlayer2', 'org.freedesktop.DBus.Properties',
                'Get', new GLib.Variant('(ss)', ['org.mpris.MediaPlayer2', 'DesktopEntry']), '(v)').catch(() => [null]);
            player.entry = entry;
            player.pid = await callerPid(this._bus, name).catch(() => 0);
            this._playerApp(player);
            const proxy = await new Promise((resolve, reject) => Gio.DBusProxy.new(this._bus,
                Gio.DBusProxyFlags.DO_NOT_AUTO_START, null, name, '/org/mpris/MediaPlayer2',
                'org.mpris.MediaPlayer2.Player', null, (o, res) => {
                    try {
                        resolve(Gio.DBusProxy.new_finish(res));
                    } catch (e) {
                        reject(e);
                    }
                }));
            if (this._players.get(name) !== player || this._destroyed)
                return;
            log(`vibeos: media player ${name}: ${player.app ?? 'no app'}`);
            player.proxy = proxy;
            const read = () => {
                player.playing = proxy.get_cached_property('PlaybackStatus')?.unpack() === 'Playing';
                this._sync();
            };
            player.changedId = proxy.connect('g-properties-changed', read);
            read();
        } catch (e) {
            logError(e, `vibeos: the media player ${name}`);
        }
    }

    // PLAYER's app: its DesktopEntry's, else its process's; looked for again while there is none (a player that comes
    // up before its window, or too busy starting to say its DesktopEntry)
    _playerApp(player) {
        player.app ??= appIdOf(player.entry ?? '') ?? (player.pid > 0 ? appIdOfPid(player.pid) : null);
        return player.app;
    }

    _dropPlayer(name) {
        const player = this._players.get(name);
        if (player?.changedId)
            player.proxy.disconnect(player.changedId);
        this._players.delete(name);
    }

    destroy() {
        this._destroyed = true;
        this._bus.signal_unsubscribe(this._smSignal);
        for (const id of this._ownerSignals)
            this._bus.signal_unsubscribe(id);
        global.display.disconnectObject(this);
        for (const name of [...this._players.keys()])
            this._dropPlayer(name);
    }
}
