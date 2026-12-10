// "Switch Session…" in the power menu of GNOME Shell Mobile's quick settings, for a phone that logs in by itself and so
// never shows GDM's session chooser. A dialog lists the sessions installed in /usr/share/wayland-sessions that Atoll
// switches between (atoll, vibeos, gnome: the helper's allow list), with the current one marked; Switch runs
// `pkexec /usr/sbin/atoll-try-session SESSION`, whose polkit action (org.atoll.session.switch) the shell's own agent
// answers with a PIN prompt. The helper sets the automatic login's session and restarts GDM, which ends this session.
// A pkexec that fails or is dismissed is only logged: nothing was changed. The item is hidden unless two sessions are
// installed and the helper is.
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import St from 'gi://St';

import * as Dialog from 'resource:///org/gnome/shell/ui/dialog.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as ModalDialog from 'resource:///org/gnome/shell/ui/modalDialog.js';

Gio._promisify(Gio.Subprocess.prototype, 'communicate_utf8_async', 'communicate_utf8_finish');

const SESSIONS_DIR = '/usr/share/wayland-sessions';
const HELPER = '/usr/sbin/atoll-try-session';
// the helper's allow list, in the order the dialog shows them
export const SESSIONS = ['atoll', 'vibeos', 'gnome'];
const MAX_TRIES = 50;

// [{id, name}] of the allowed sessions that have a .desktop file in `dir`, Name in the user's language
export function installedSessions(dir = SESSIONS_DIR) {
    const found = [];
    for (const id of SESSIONS) {
        const keyFile = new GLib.KeyFile();
        try {
            keyFile.load_from_file(`${dir}/${id}.desktop`, GLib.KeyFileFlags.NONE);
        } catch {
            continue;
        }
        let hidden = false;
        try {
            hidden = keyFile.get_boolean('Desktop Entry', 'Hidden');
        } catch {
            // no Hidden key
        }
        if (hidden)
            continue;
        let name = id;
        try {
            name = keyFile.get_locale_string('Desktop Entry', 'Name', null);
        } catch {
            // an unreadable Name leaves the id
        }
        found.push({id, name});
    }
    return found;
}

// The session this shell runs in: its mode where the mode is a session's name (the atoll mode), else what GDM put in
// XDG_SESSION_DESKTOP
function currentSession() {
    const mode = Main.sessionMode.currentMode;
    if (SESSIONS.includes(mode))
        return mode;
    const desktop = GLib.getenv('XDG_SESSION_DESKTOP');
    return SESSIONS.includes(desktop) ? desktop : null;
}

async function pkexec(argv) {
    const process = Gio.Subprocess.new(argv, Gio.SubprocessFlags.STDERR_PIPE | Gio.SubprocessFlags.STDOUT_PIPE);
    const [, stderr] = await process.communicate_utf8_async(null, null);
    return {status: process.get_exit_status(), stderr: stderr ?? ''};
}

export class SessionSwitch {
    // gettext: the extension's. The rest is the system's; a test passes its own. spawn(argv) resolves to
    // {status, stderr}; current() names the running session
    constructor({gettext, sessionsDir = SESSIONS_DIR, helper = HELPER, spawn = pkexec, current = currentSession}) {
        this._ = gettext;
        this._sessionsDir = sessionsDir;
        this._helper = helper;
        this._spawn = spawn;
        this._current = current;
        this._dialog = null;
        this._item = null;
        this._menu = null;
        this._openId = 0;
        this._retryId = 0;
        this._tries = 0;
        this._attach();
    }

    // The quick settings build their indicators after asynchronous imports, so the menu may not exist yet at enable()
    // Gives up after 50 tries (10 s), as bootloader.js does.
    _attach() {
        this._retryId = 0;
        const menu = Main.panel.statusArea.quickSettings?._system?._systemItem?.menu;
        if (!menu) {
            if (++this._tries >= MAX_TRIES) {
                console.warn('Atoll: no power menu for Switch Session');
                return;
            }
            this._retryId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 200, () => {
                this._attach();
                return GLib.SOURCE_REMOVE;
            });
            return;
        }
        this._menu = menu;
        // at the end, with Log Out and Switch User: a session is the next thing after a user
        this._item = menu.addAction(this._('Switch Session…'), () => {
            Main.panel.closeQuickSettings();
            this._choose();
        });
        // sessions installed or removed while the shell runs show at the next opening
        this._openId = menu.connect('open-state-changed', (_menu, open) => open && this._sync());
        this._sync();
    }

    _sync() {
        this._item.visible = GLib.file_test(this._helper, GLib.FileTest.EXISTS) &&
            installedSessions(this._sessionsDir).length >= 2;
    }

    get item() {
        return this._item;
    }

    get dialog() {
        return this._dialog;
    }

    // the dialog's rows: {id, current, button}
    get rows() {
        return this._rows ?? [];
    }

    _choose() {
        if (this._dialog)
            return;
        const sessions = installedSessions(this._sessionsDir);
        const current = this._current();
        const dialog = new ModalDialog.ModalDialog({destroyOnClose: true});
        dialog.contentLayout.add_child(new Dialog.MessageDialogContent({
            title: this._('Switch Session'),
            description: this._('The phone signs you out and logs in to the session you choose, now and at every ' +
                'start. Unsaved work is lost.'),
        }));
        const list = new St.BoxLayout({orientation: Clutter.Orientation.VERTICAL, style_class: 'message-dialog-content', x_expand: true});
        dialog.contentLayout.add_child(list);

        let chosen = sessions.find(s => s.id !== current)?.id ?? null;
        this._rows = sessions.map(({id, name}) => {
            const isCurrent = id === current;
            const box = new St.BoxLayout({orientation: Clutter.Orientation.VERTICAL, x_expand: true});
            box.add_child(new St.Label({text: name, style_class: 'message-dialog-title'}));
            if (isCurrent) {
                box.add_child(new St.Label({text: this._('Current session'),
                    style_class: 'message-dialog-description'}));
            }
            const check = new St.Icon({icon_name: 'object-select-symbolic', icon_size: 16, y_align: Clutter.ActorAlign.CENTER});
            const row = new St.BoxLayout({x_expand: true});
            row.add_child(box);
            row.add_child(check);
            const button = new St.Button({
                child: row, toggle_mode: true, can_focus: true, x_expand: true, style_class: 'button',
                accessible_name: isCurrent ? `${name}, ${this._('Current session')}` : name,
            });
            button.connect('clicked', () => {
                chosen = id;
                sync();
            });
            list.add_child(button);
            return {id, current: isCurrent, button, check, name};
        });
        const sync = () => {
            for (const r of this._rows) {
                r.button.checked = r.id === chosen;
                r.check.visible = r.id === chosen;
            }
            const ok = chosen !== null && chosen !== current;
            this._switchButton.reactive = ok;
            this._switchButton.can_focus = ok;
        };

        dialog.addButton({label: this._('Cancel'), action: () => dialog.close(), key: Clutter.KEY_Escape});
        this._switchButton = dialog.addButton({
            label: this._('Switch'),
            default: true,
            action: () => {
                if (chosen === null || chosen === current)
                    return;
                dialog.close();
                this._switch(chosen).catch(logError);
            },
        });
        sync();
        dialog.connect('closed', () => {
            if (this._dialog === dialog)
                this._dialog = null;
        });
        this._dialog = dialog;
        dialog.open();
    }

    async _switch(id) {
        try {
            const {status, stderr} = await this._spawn(['pkexec', this._helper, id]);
            // 126: the PIN dialog dismissed, 127: not authorized; nothing was changed either way
            if (status !== 0)
                console.warn(`Atoll: switching to ${id}: pkexec exited ${status}: ${stderr.trim()}`);
        } catch (e) {
            console.warn(`Atoll: switching to ${id}: ${e.message}`);
        }
    }

    destroy() {
        if (this._retryId)
            GLib.source_remove(this._retryId);
        this._retryId = 0;
        if (this._openId)
            this._menu.disconnect(this._openId);
        this._openId = 0;
        this._dialog?.close();
        this._dialog = null;
        this._item?.destroy();
        this._item = null;
        this._menu = null;
    }
}
