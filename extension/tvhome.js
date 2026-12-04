// The home screen on a TV or monitor plugged into the phone (owner, 12-04): where the shell drew only its wallpaper, a
// second VibeOS launcher, `vibeos-launcher --external`. It is a process of its own, with a bus name of its own
// (vibeos.Launcher.External): it shows the phone's home and dock as they are, never writes them (the phone stays the
// only editor), and has the app drawer and its search, for a mouse and a hardware keyboard. An app started from it
// opens on that display, maximized (service.js Launch, launch.js launchOn).
//
// It is there while a display other than the phone's own panel is joined to it (not mirrored), and goes when that
// display is unplugged or turned off. While the display is there, a crash of it brings it back after a wait that
// grows; it never touches the phone's launcher, nor the phone's launcher (home.js) it. Its window is that display's
// desktop: under every window, on every workspace, in no window list, fullscreen on it.
//
// Locked, it is never seen, and fails closed. Its window stays hidden from the moment it appears until the lock screen
// has gone up and then down again (the session starts locked: before that first lock, the lock screen's "not showing"
// is no unlock), and is hidden again as the phone locks. Over that display, a cover with the clock stands in for it,
// under the lock screen should that display be the main one. The locked shell hides every window anyway (its window
// group), and the lock screen holds every input: the hiding here is the launcher's own, so that no state the lock
// screen is unsure of can show it.
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

import {LAUNCHER} from './home.js';
import {DATE_LONG, formatDate} from './l10n.js';
import {externalMonitor} from './screens.js';

export const EXTERNAL_NAME = 'vibeos.Launcher.External';
const RESPAWN_MIN_MS = 1000;
const RESPAWN_MAX_MS = 60000;
const RAN_LONG_US = 30 * 1000000;      // a run this long: the next crash waits the shortest time again

export class ExternalHome {
    // home: home.js's Home (told of this one, for isLauncher); keyguard: the lock screen
    constructor(home, keyguard) {
        this._home = home;
        this._keyguard = keyguard;
        this._tv = null;                // {index, connector}
        this._client = null;
        this._pid = 0;
        this._window = null;
        this._owner = null;             // EXTERNAL_NAME's owner, once known to be this client's process
        this._respawnId = 0;
        this._respawnMs = RESPAWN_MIN_MS;
        this._startedAt = 0;
        this._placeLater = 0;
        this._destroyed = false;
        // the lock screen has been up since the session started: only its going down after that is an unlock
        this._lockSeen = !!keyguard.showing;
        this._unlocked = false;

        this._buildCover();
        global.display.connectObject('window-created', (_d, win) => this._windowCreated(win), this);
        Main.layoutManager.connectObject('monitors-changed', () => this._sync(), this);
        keyguard.connectObject('changed', () => this._lockChanged(), this);
        this._watchId = Gio.bus_watch_name(Gio.BusType.SESSION, EXTERNAL_NAME, Gio.BusNameWatcherFlags.NONE,
            (_c, _name, owner) => this._nameAppeared(owner), () => {
                this._owner = null;
            });
        home.external = this;
        this._sync();
    }

    // whether win is this launcher's window
    isLauncher(win) {
        return win !== null && win === this._window;
    }

    // the monitor an app started by the bus name `sender` opens on: the TV's, when the caller is this launcher, else
    // null
    monitorFor(sender) {
        return this._tv && this._owner && sender === this._owner ? this._tv.index : null;
    }

    // ---- the display

    _sync() {
        if (this._destroyed)
            return;
        const tv = externalMonitor();
        const was = this._tv;
        this._tv = tv;
        if (!tv) {
            if (was) {
                console.log(`vibeos: tv: ${was.connector} gone: its launcher stops`);
                this._stop();
            }
        } else if (!was || !this._client && !this._respawnId) {
            console.log(`vibeos: tv: ${tv.connector} (monitor ${tv.index}): its launcher starts`);
            this._respawnMs = RESPAWN_MIN_MS;
            this._spawn();
        } else if (this._window) {
            this._place(this._window, 'the displays changed');
        }
        this._syncShown();
    }

    // ---- the launcher's process

    _spawn() {
        const launcher = new Gio.SubprocessLauncher({flags: Gio.SubprocessFlags.NONE});
        let client;
        try {
            client = Meta.WaylandClient.new_subprocess(global.context, launcher, [...LAUNCHER, '--external']);
        } catch (e) {
            logError(e, 'vibeos: tv: cannot start its launcher');
            return;
        }
        this._client = client;
        const proc = client.get_subprocess();
        this._pid = Number(proc.get_identifier()) || 0;
        this._startedAt = GLib.get_monotonic_time();
        proc.wait_async(null, () => {
            // stopped here (the display went, the extension stops): nothing more to do
            if (this._client !== client)
                return;
            this._client = null;
            this._window = null;
            this._pid = 0;
            this._owner = null;
            if (this._destroyed || !this._tv)
                return;
            if (GLib.get_monotonic_time() - this._startedAt > RAN_LONG_US)
                this._respawnMs = RESPAWN_MIN_MS;
            const wait = this._respawnMs;
            this._respawnMs = Math.min(this._respawnMs * 2, RESPAWN_MAX_MS);
            console.warn(`vibeos: tv: its launcher exited (${proc.get_exit_status()}), starting it again in ${wait} ms`);
            this._respawnId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, wait, () => {
                this._respawnId = 0;
                if (!this._destroyed && this._tv && !this._client)
                    this._spawn();
                return GLib.SOURCE_REMOVE;
            });
        });
    }

    _stop() {
        if (this._respawnId)
            GLib.source_remove(this._respawnId);
        this._respawnId = 0;
        const client = this._client;
        this._client = null;
        this._window?.disconnectObject(this);
        this._window = null;
        this._pid = 0;
        this._owner = null;
        client?.get_subprocess()?.force_exit();
    }

    // the bus name's owner is taken for this launcher only when it is this client's process
    _nameAppeared(owner) {
        this._owner = null;
        const pid = this._pid;
        if (!pid)
            return;
        Gio.DBus.session.call('org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus',
            'GetConnectionUnixProcessID', new GLib.Variant('(s)', [owner]), new GLib.VariantType('(u)'),
            Gio.DBusCallFlags.NONE, -1, null, (bus, res) => {
                let got = -1;
                try {
                    [got] = bus.call_finish(res).deepUnpack();
                } catch {}
                if (got === pid && this._pid === pid)
                    this._owner = owner;
                else
                    console.warn(`vibeos: tv: ${EXTERNAL_NAME} is owned by another process (${got}, not ${pid})`);
            });
    }

    // ---- its window

    _windowCreated(win) {
        if (!this._client?.owns_window(win))
            return;
        this._window = win;
        win.set_type(Meta.WindowType.DESKTOP);
        win.stick();
        win.connectObject('unmanaged', () => {
            if (this._window === win)
                this._window = null;
        }, 'shown', () => {
            this._place(win, 'shown');
            this._syncShown();
        }, 'notify::fullscreen', () => {
            if (!win.is_fullscreen())
                this._place(win, 'left fullscreen');
        }, this);
        this._syncShown();
        this._place(win, 'created');
    }

    // fullscreen on the TV, at its size, once mutter is done with what it is doing to the window
    _place(win, why) {
        if (this._placeLater)
            return;
        this._placeLater = global.compositor.get_laters().add(Meta.LaterType.BEFORE_REDRAW, () => {
            this._placeLater = 0;
            if (win !== this._window || !this._tv)
                return GLib.SOURCE_REMOVE;
            const index = this._tv.index;
            if (win.get_monitor() !== index)
                win.move_to_monitor(index);
            if (!win.is_fullscreen())
                win.make_fullscreen();
            const g = global.display.get_monitor_geometry(index);
            const r = win.get_frame_rect();
            if (r.x !== g.x || r.y !== g.y || r.width !== g.width || r.height !== g.height) {
                console.log(`vibeos: tv: fit (${why}): ${r.width}x${r.height}+${r.x}+${r.y} to the display's ` +
                    `${g.width}x${g.height}+${g.x}+${g.y}`);
                win.move_resize_frame(false, g.x, g.y, g.width, g.height);
            }
            return GLib.SOURCE_REMOVE;
        });
    }

    // ---- locked

    _lockChanged() {
        const showing = !!this._keyguard.showing;
        if (showing) {
            this._lockSeen = true;
            if (this._unlocked)
                this._tellLocked();
            this._unlocked = false;
        } else if (this._lockSeen) {
            this._unlocked = true;
        }
        this._syncShown();
    }

    // the launcher goes back to rest (no menu, no drawer, no search) while nobody sees it
    _tellLocked() {
        if (!this._owner)
            return;
        Gio.DBus.session.call(this._owner, '/vibeos/Launcher', 'vibeos.Launcher', 'Locked', null, null,
            Gio.DBusCallFlags.NO_AUTO_START, 1000, null, null);
    }

    // the window shown only while unlocked; the cover over the TV while locked
    _syncShown() {
        const show = this._unlocked && !this._keyguard.showing;
        const actor = this._window?.get_compositor_private() ?? null;
        if (actor && actor !== this._actor) {
            this._actor?.disconnectObject(this);
            this._actor = actor;
            // mutter shows a window's actor again as it maps it, and the lock screen's occlusion shows the actors it
            // hid as it ends: hidden again at once while locked
            actor.connectObject('notify::visible', () => {
                if (actor.visible && !(this._unlocked && !this._keyguard.showing))
                    actor.hide();
            }, 'destroy', () => {
                if (this._actor === actor)
                    this._actor = null;
            }, this);
        }
        if (actor && actor.visible !== show)
            actor.visible = show;
        const tv = this._tv;
        if (tv && !show) {
            const g = global.display.get_monitor_geometry(tv.index);
            this._cover.set_position(g.x, g.y);
            this._cover.set_size(g.width, g.height);
            this._tickClock();
            this._cover.show();
        } else {
            this._cover.hide();
        }
    }

    _buildCover() {
        this._cover = new St.Widget({
            name: 'vibeosExternalCover',
            reactive: true,
            visible: false,
            style: 'background-color: black;',
            layout_manager: new Clutter.BinLayout(),
        });
        const box = new St.BoxLayout({
            orientation: Clutter.Orientation.VERTICAL,
            x_align: Clutter.ActorAlign.CENTER,
            y_align: Clutter.ActorAlign.CENTER,
            x_expand: true,
            y_expand: true,
        });
        this._time = new St.Label({style: 'color: #E0E0E0; font-size: 120px; font-weight: 600;',
            x_align: Clutter.ActorAlign.CENTER});
        this._date = new St.Label({style: 'color: #E0E0E0; font-size: 32px; font-weight: 700;',
            x_align: Clutter.ActorAlign.CENTER});
        box.add_child(this._time);
        box.add_child(this._date);
        this._cover.add_child(box);
        // chrome: over every window, under the lock screen (top chrome) should the TV be the main display
        Main.layoutManager.addChrome(this._cover);
        this._clockId = 0;
        this._interface = new Gio.Settings({schema_id: 'org.gnome.desktop.interface'});
        this._cover.connectObject('notify::visible', () => this._runClock(), this);
    }

    _runClock() {
        if (this._clockId)
            GLib.source_remove(this._clockId);
        this._clockId = 0;
        if (!this._cover.visible)
            return;
        this._tickClock();
        const now = GLib.DateTime.new_now_local();
        const ms = Math.max(200, 60000 - now.get_second() * 1000 - Math.floor(now.get_microsecond() / 1000));
        this._clockId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
            this._clockId = 0;
            this._runClock();
            return GLib.SOURCE_REMOVE;
        });
    }

    _tickClock() {
        const now = GLib.DateTime.new_now_local();
        // as the lock screen's (keyguard.js), the date in the session's language
        const h24 = this._interface.get_string('clock-format') === '24h';
        this._time.text = now.format(h24 ? '%H:%M' : '%-I:%M');
        this._date.text = formatDate(now, DATE_LONG);
    }

    destroy() {
        this._destroyed = true;
        this._stop();
        if (this._placeLater)
            global.compositor.get_laters().remove(this._placeLater);
        if (this._clockId)
            GLib.source_remove(this._clockId);
        Gio.bus_unwatch_name(this._watchId);
        global.display.disconnectObject(this);
        Main.layoutManager.disconnectObject(this);
        this._keyguard.disconnectObject(this);
        this._actor?.disconnectObject(this);
        this._cover.destroy();
        if (this._home.external === this)
            this._home.external = null;
    }
}
