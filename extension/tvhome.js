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
// A display plugged into a locked phone is off until the unlock (tvhold.js), and this launcher starts as it comes on:
// at once when the phone was unlocked. A lock after that is the phone's alone (owner, 12-05): the launcher stays
// on the TV as it is, and works, with whatever was opened from it (keyguard.js, power.js). It runs only for a display
// the hold lets show, so that a display held off black never gets it.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

import {LAUNCHER} from './home.js';
import {externalMonitor} from './screens.js';

export const EXTERNAL_NAME = 'vibeos.Launcher.External';
const RESPAWN_MIN_MS = 1000;
const RESPAWN_MAX_MS = 60000;
const RAN_LONG_US = 30 * 1000000;      // a run this long: the next crash waits the shortest time again

export class ExternalHome {
    // home: home.js's Home (told of this one, for isLauncher); hold: the displays' hold (tvhold.js)
    constructor(home, hold) {
        this._home = home;
        this._hold = hold;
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

        global.display.connectObject('window-created', (_d, win) => this._windowCreated(win), this);
        Main.layoutManager.connectObject('monitors-changed', () => this._sync(), this);
        hold.connectObject('changed', () => this._sync(), this);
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
        let tv = externalMonitor();
        // held off: black until the unlock, no launcher
        if (tv && !this._hold.allows(tv.connector))
            tv = null;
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
    }

    // ---- the launcher's process

    _spawn() {
        const launcher = new Gio.SubprocessLauncher({flags: Gio.SubprocessFlags.NONE});
        let client;
        try {
            // fullscreen on the TV's output from its first frame (mutter would put it on the phone's screen first)
            client = Meta.WaylandClient.new_subprocess(global.context, launcher,
                [...LAUNCHER, '--external', this._tv.connector]);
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
        }, 'shown', () => this._place(win, 'shown'), 'notify::fullscreen', () => {
            if (!win.is_fullscreen())
                this._place(win, 'left fullscreen');
        }, this);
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

    destroy() {
        this._destroyed = true;
        this._stop();
        if (this._placeLater)
            global.compositor.get_laters().remove(this._placeLater);
        Gio.bus_unwatch_name(this._watchId);
        global.display.disconnectObject(this);
        Main.layoutManager.disconnectObject(this);
        this._hold.disconnectObject(this);
        if (this._home.external === this)
            this._home.external = null;
    }
}
