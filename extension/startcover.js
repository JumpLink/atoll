// The cover over the phone's session from the first thing the extension does until its lock screen is up
// (extension.js), so that the session fails closed: black over every monitor, over everything the shell draws, windows
// included (nothing goes straight to the display under it: scanout.js), with the boot splash's picture on it once it
// is on the screen (endcover.js's pictures, in their places), and every touch and key going to it. Without it the
// phone came up unlocked when the lock screen did not: the stage was shown after the 15 s the startup is held for
// (patches/gnome-shell/0004) whether the lock screen was up or not, a throw while the phone's UI was built or locked
// still let the stage go, and one in enable() left GNOME's own UI with no lock at all.
//
// It goes only once the lock screen has locked (lockedUp()). If it never does (something threw, or nothing came of it
// LOCK_DEADLINE_S after the start), the cover stays and the session starts again (restart()): gnome-session is asked
// to log out, and GDM's timed login (session/vibeos-gdm-timed-login) or vibeos.service brings the session back,
// locked; a shell still there EXIT_AFTER_S later exits, as a crashed one, which ends the session too. Never unlocked.
// The restarts in a row without a lock screen are counted since the phone started (~/.local/state/vibeos/
// start-failures, with the boot's id): the first comes RESTART_DELAYS_S[0] after the failure, the next ones later and
// later, so that a session that can never lock does not start again and again at full speed.
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Shell from 'gi://Shell';
import St from 'gi://St';
import System from 'system';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

import {chosenThemeDir, loadPicture, placePicture} from './endcover.js';
import {Color, cogl} from './palette.js';
import {overWindows} from './scanout.js';

// the lock screen up this long after the start at most (a Galaxy S10e locks ~2.5 s after the extension starts)
export const LOCK_DEADLINE_S = 60;
// after the 1st, 2nd, 3rd and later failure in a row since the phone started: the wait before the session starts again
export const RESTART_DELAYS_S = [2, 30, 300];
// a session asked to end and still here this long after: the shell exits
export const EXIT_AFTER_S = 15;
// the exit status then: a failure to systemd (GNOME Shell's unit counts 1 as a clean exit), which ends the session
const EXIT_STATUS = 2;
// gnome-session's Logout mode that asks nothing and waits for no inhibitor (GsmManagerLogoutMode)
const LOGOUT_FORCE = 2;

const FAILURES_FILE = GLib.build_filenamev([GLib.get_user_state_dir(), 'vibeos', 'start-failures']);

function bootId() {
    try {
        return new TextDecoder().decode(GLib.file_get_contents('/proc/sys/kernel/random/boot_id')[1]).trim();
    } catch {
        return '';
    }
}

// the failures in a row since the phone started: "<boot id> <count>"; 0 for another boot's, or none
export function readFailures(file = FAILURES_FILE, boot = bootId()) {
    try {
        const [id, count] = new TextDecoder().decode(GLib.file_get_contents(file)[1]).trim().split(/\s+/);
        return id === boot ? Math.max(0, Number.parseInt(count, 10) || 0) : 0;
    } catch {
        return 0;
    }
}

export function writeFailures(count, file = FAILURES_FILE, boot = bootId()) {
    try {
        GLib.mkdir_with_parents(GLib.path_get_dirname(file), 0o700);
        GLib.file_set_contents(file, `${boot} ${count}\n`);
    } catch (e) {
        logError(e, 'vibeos: counting the starts without a lock screen');
    }
}

// the wait before the session starts again, after @failures failures in a row before this one
export function restartDelay(failures) {
    return RESTART_DELAYS_S[Math.min(failures, RESTART_DELAYS_S.length - 1)];
}

function exitShell() {
    log(`vibeos: the session did not end: the shell exits (${EXIT_STATUS})`);
    System.exit(EXIT_STATUS);
}

// The session ends, to start again locked; the shell exits if gnome-session cannot be asked
export function endSession() {
    log('vibeos: no lock screen: the session ends, to start again');
    Gio.DBus.session.call('org.gnome.SessionManager', '/org/gnome/SessionManager', 'org.gnome.SessionManager',
        'Logout', new GLib.Variant('(u)', [LOGOUT_FORCE]), null, Gio.DBusCallFlags.NONE, -1, null, (bus, res) => {
            try {
                bus.call_finish(res);
            } catch (e) {
                logError(e, 'vibeos: gnome-session\'s Logout');
                exitShell();
            }
        });
}

export class StartCover {
    // @onDeadline: called once, LOCK_DEADLINE_S after the start, if the cover is still up then
    constructor(onDeadline) {
        this._pictures = null;
        this._picturesId = 0;
        this._restartId = 0;
        this._exitId = 0;
        this.restarting = false;
        this.actor = new St.Widget({name: 'vibeosStartCover', reactive: true, background_color: cogl(Color.black)});
        this._layout();
        // the last of the stage's children, over uiGroup and everything in it, and kept the last
        global.stage.add_child(this.actor);
        global.stage.connectObject('child-added', () => global.stage.set_child_above_sibling(this.actor, null), this);
        overWindows(this.actor);
        Main.layoutManager.connectObject('monitors-changed', () => this._layout(), this);
        // every touch and key to the cover, none of the shell's bindings or gestures
        this._grab = Main.pushModal(this.actor, {actionMode: Shell.ActionMode.NONE});
        this._deadlineId = GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, LOCK_DEADLINE_S, () => {
            this._deadlineId = 0;
            onDeadline();
            return GLib.SOURCE_REMOVE;
        });
        // the boot splash's picture, decoded when the shell has nothing else to do: not at all on a start that locks
        // at once, the cover never shown
        this._picturesId = GLib.idle_add(GLib.PRIORITY_LOW, () => {
            this._picturesId = 0;
            this._addPictures();
            return GLib.SOURCE_REMOVE;
        });
    }

    // the whole stage black, each monitor's picture on it
    _layout() {
        this.actor.destroy_all_children();
        this.actor.set_position(0, 0);
        this.actor.set_size(global.stage.width, global.stage.height);
        if (!this._pictures)
            return;
        for (const monitor of Main.layoutManager.monitors) {
            const at = placePicture(monitor, monitor.geometry_scale, this._pictures.boot, this._pictures.logo);
            if (!at)
                continue;
            this.actor.add_child(new Clutter.Actor({
                content: this._pictures[at.picture].content,
                x: at.x, y: at.y, width: at.width, height: at.height,
            }));
        }
    }

    _addPictures() {
        if (this._picturesId)
            GLib.source_remove(this._picturesId);
        this._picturesId = 0;
        if (this._pictures || !this.actor)
            return;
        try {
            const dir = chosenThemeDir();
            this._pictures = {
                boot: loadPicture(GLib.build_filenamev([dir, 'boot.png'])),
                logo: loadPicture(GLib.build_filenamev([dir, 'logo.png'])),
            };
            this._layout();
        } catch (e) {
            // black alone
            logError(e, 'vibeos: the boot splash\'s picture on the start cover');
        }
    }

    // No lock screen: the cover stays and the session starts again, at once or later as the failures in a row have it
    restart() {
        if (this.restarting || !this.actor)
            return;
        this.restarting = true;
        if (this._deadlineId)
            GLib.source_remove(this._deadlineId);
        this._deadlineId = 0;
        this._addPictures();
        const failures = readFailures();
        writeFailures(failures + 1);
        const delay = restartDelay(failures);
        log(`vibeos: no lock screen (${failures + 1} start(s) in a row): the screen stays covered, and the session ` +
            `starts again in ${delay} s`);
        this._restartId = GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, delay, () => {
            this._restartId = 0;
            endSession();
            this._exitId = GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, EXIT_AFTER_S, () => {
                this._exitId = 0;
                exitShell();
                return GLib.SOURCE_REMOVE;
            });
            return GLib.SOURCE_REMOVE;
        });
    }

    // The lock screen has locked: the starts are counted from 0 again, and the cover goes
    lockedUp() {
        if (readFailures() > 0)
            writeFailures(0);
        this.destroy();
    }

    destroy() {
        for (const id of [this._deadlineId, this._picturesId, this._restartId, this._exitId]) {
            if (id)
                GLib.source_remove(id);
        }
        this._deadlineId = this._picturesId = this._restartId = this._exitId = 0;
        global.stage.disconnectObject(this);
        Main.layoutManager.disconnectObject(this);
        if (this._grab)
            Main.popModal(this._grab);
        this._grab = null;
        this.actor?.destroy();
        this.actor = null;
        this._pictures = null;
    }
}
