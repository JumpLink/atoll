// The screen for a power off or a restart from the power menu (powermenu.js): black over every monitor at once, over
// everything the shell draws (the lock screen and the system's dialogs too), with the boot splash's own picture on it,
// and no touch or key reaching anything, until the system takes the shell down. Without it the panel kept whatever the
// shell drew last (the menu going, the home screen under it) for the seconds the shutdown takes, and after the shell
// had gone.
//
// The picture is Plymouth's theme's, the one plymouthd.conf chooses (the vibeos theme, image/splash/vibeos, the same on
// every device), and placed by its own rule (vibeos.script): boot.png over a monitor whose panel is its size, pixel for
// pixel (the logo where the bootloader and the boot splash have it), else logo.png in the monitor's middle at its own
// pixels, never stretched. Without the theme's pictures, black alone. Plymouth's shutdown splash, when it takes the
// panel over after the shell, draws the same.
import Clutter from 'gi://Clutter';
import Cogl from 'gi://Cogl';
import GdkPixbuf from 'gi://GdkPixbuf';
import GLib from 'gi://GLib';
import Shell from 'gi://Shell';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

import {Color, cogl} from './palette.js';
import {overWindows} from './scanout.js';

export const THEME_DIR = '/usr/share/plymouth/themes/vibeos';
// where plymouthd looks for its theme's name: its own configuration, then the system's defaults
export const PLYMOUTH_CONFS = ['/etc/plymouth/plymouthd.conf', '/usr/share/plymouth/plymouthd.defaults'];
// the cover on screen this long (a few frames) before the system is asked: what the panel shows is what it keeps
export const SHOWN_MS = 100;
// still here this long after the system was asked: the power off did not come (refused, or stuck), and the cover goes
// so that the phone can be used
export const GIVE_UP_MS = 60000;

// Where the picture goes on a monitor at (x, y, width, height) logical pixels and @scale screen pixels to each, given
// the theme's two pictures' sizes in screen pixels (null for one that is not there): {picture: 'boot' or 'logo', x, y,
// width, height} in logical pixels, or null for none
export function placePicture(monitor, scale, boot, logo) {
    const s = scale > 0 ? scale : 1;
    const snap = v => Math.round(v * s) / s;
    if (boot && boot.width === Math.round(monitor.width * s) && boot.height === Math.round(monitor.height * s))
        return {picture: 'boot', x: monitor.x, y: monitor.y, width: monitor.width, height: monitor.height};
    if (!logo)
        return null;
    const width = logo.width / s, height = logo.height / s;
    return {
        picture: 'logo',
        x: snap(monitor.x + Math.floor((monitor.width * s - logo.width) / 2) / s),
        y: snap(monitor.y + Math.floor((monitor.height * s - logo.height) / 2) / s),
        width, height,
    };
}

// The folder of the theme Plymouth shows, as plymouthd finds it: the first of @confs that names one (Theme=), in
// @themes. Asked at each power off, not once: the device package of an earlier release named the same theme otherwise,
// and the shell can be upgraded before it, or a theme be chosen (plymouth-set-default-theme) while it runs.
// THEME_DIR when none names one.
export function chosenThemeDir(confs = PLYMOUTH_CONFS, themes = '/usr/share/plymouth/themes') {
    for (const conf of confs) {
        let text;
        try {
            text = new TextDecoder().decode(GLib.file_get_contents(conf)[1]);
        } catch {
            continue;
        }
        const name = text.match(/^\s*Theme\s*=\s*(\S+)\s*$/m)?.[1];
        if (name)
            return GLib.build_filenamev([themes, name]);
    }
    return THEME_DIR;
}

// a picture of the theme as content to draw, and its size in screen pixels; null when it is not there (or unreadable)
export function loadPicture(path) {
    try {
        const pixbuf = GdkPixbuf.Pixbuf.new_from_file(path);
        const content = St.ImageContent.new_with_preferred_size(pixbuf.width, pixbuf.height);
        content.set_bytes(global.stage.context.get_backend().get_cogl_context(), pixbuf.read_pixel_bytes(),
            pixbuf.has_alpha ? Cogl.PixelFormat.RGBA_8888 : Cogl.PixelFormat.RGB_888, pixbuf.width, pixbuf.height,
            pixbuf.rowstride);
        return {content, width: pixbuf.width, height: pixbuf.height};
    } catch {
        return null;
    }
}

export class EndCover {
    // @themeDir: the theme's folder; by default the one plymouthd.conf chooses at the power off
    constructor({themeDir = null} = {}) {
        this._themeDir = themeDir;
        this.actor = null;
        this._grab = null;
        this._pictures = null;
        this._giveUpId = 0;
        this._shownId = 0;
        this._monitorsId = 0;
    }

    get showing() {
        return this.actor !== null;
    }

    // Covers the screen and asks the system (@ask: resolves once it was asked, throws when it says no). The cover stays
    // until the shell goes; if the system said no, or nothing came of it for GIVE_UP_MS, it goes and the shell is back.
    // A cover that cannot be put up does not keep the system from being asked.
    async end(ask) {
        if (this.actor)
            return;
        let covered = true;
        try {
            this._show();
        } catch (e) {
            logError(e, 'vibeos: the end cover');
            this.hide();
            covered = false;
        }
        if (covered) {
            await new Promise(resolve => {
                this._shownId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, SHOWN_MS, () => {
                    this._shownId = 0;
                    resolve();
                    return GLib.SOURCE_REMOVE;
                });
            });
            // gone meanwhile (the extension disabled): nothing is asked
            if (!this.actor)
                return;
        }
        try {
            await ask();
        } catch (e) {
            log(`vibeos: the power off or restart did not start: ${e.message}`);
            this.hide();
            return;
        }
        if (!this.actor)
            return;
        this._giveUpId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, GIVE_UP_MS, () => {
            this._giveUpId = 0;
            log('vibeos: no power off or restart came: the shell is back');
            this.hide();
            return GLib.SOURCE_REMOVE;
        });
    }

    _show() {
        this.actor = new St.Widget({name: 'vibeosEndCover', reactive: true, background_color: cogl(Color.black)});
        this._layout();
        // the last of the stage's children: over uiGroup, which holds everything else the shell draws
        global.stage.add_child(this.actor);
        overWindows(this.actor);
        // every touch and key to the cover, and none of the shell's own bindings or gestures
        this._grab = Main.pushModal(this.actor, {actionMode: Shell.ActionMode.NONE});
        this._monitorsId = Main.layoutManager.connect('monitors-changed', () => this._layout());
    }

    // the whole stage black, each monitor's picture on it
    _layout() {
        this.actor.destroy_all_children();
        this.actor.set_position(0, 0);
        this.actor.set_size(global.stage.width, global.stage.height);
        if (!this._pictures) {
            const dir = this._themeDir ?? chosenThemeDir();
            this._pictures = {
                boot: loadPicture(GLib.build_filenamev([dir, 'boot.png'])),
                logo: loadPicture(GLib.build_filenamev([dir, 'logo.png'])),
            };
        }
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

    hide() {
        if (this._shownId)
            GLib.source_remove(this._shownId);
        this._shownId = 0;
        if (this._giveUpId)
            GLib.source_remove(this._giveUpId);
        this._giveUpId = 0;
        if (this._monitorsId)
            Main.layoutManager.disconnect(this._monitorsId);
        this._monitorsId = 0;
        if (this._grab)
            Main.popModal(this._grab);
        this._grab = null;
        this.actor?.destroy();
        this.actor = null;
        this._pictures = null;
    }

    destroy() {
        this.hide();
    }
}
