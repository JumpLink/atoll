// "Restart to Bootloader…" in the power menu of GNOME Shell Mobile's quick settings, for a device whose device tree
// declares the bootloader as a reboot mode (the 6T: pm8998's pon node has mode-bootloader). It asks first, in a dialog
// like GNOME's own restart, then does what `systemctl reboot bootloader` does: logind's SetRebootParameter("bootloader")
// and Reboot. The kernel's reboot-mode driver turns the parameter into the mode the bootloader reads at the next start.
// Debian's polkit policy lets the active session do both without asking (org.freedesktop.login1.set-reboot-parameter
// and .reboot, allow_active yes), so the package ships no rule; the item is shown only where GNOME's own Restart is.
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

import * as Dialog from 'resource:///org/gnome/shell/ui/dialog.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as ModalDialog from 'resource:///org/gnome/shell/ui/modalDialog.js';
import * as PopupMenu from 'resource:///org/gnome/shell/ui/popupMenu.js';
import * as SystemActions from 'resource:///org/gnome/shell/misc/systemActions.js';

Gio._promisify(Gio.DBusConnection.prototype, 'call', 'call_finish');

const DEVICE_TREE = '/proc/device-tree';
const MODE = 'bootloader';
const MAX_TRIES = 50;

// Whether a node anywhere under `root` has the property mode-bootloader, the reboot-mode binding's name for it
export function hasBootloaderMode(root = DEVICE_TREE) {
    const stack = [Gio.File.new_for_path(root)];
    while (stack.length) {
        const dir = stack.pop();
        let children;
        try {
            children = dir.enumerate_children('standard::name,standard::type',
                Gio.FileQueryInfoFlags.NOFOLLOW_SYMLINKS, null);
        } catch {
            continue;
        }
        for (const info of children) {
            if (info.get_name() === `mode-${MODE}`)
                return true;
            if (info.get_file_type() === Gio.FileType.DIRECTORY)
                stack.push(dir.get_child(info.get_name()));
        }
        children.close(null);
    }
    return false;
}

function logind(method, signature, args) {
    return Gio.DBus.system.call('org.freedesktop.login1', '/org/freedesktop/login1',
        'org.freedesktop.login1.Manager', method, new GLib.Variant(signature, args), null,
        Gio.DBusCallFlags.NONE, -1, null);
}

export class RestartToBootloader {
    // gettext: the extension's. systemActions and deviceTree are the shell's and the kernel's; a test passes its own
    constructor({gettext, systemActions = SystemActions.getDefault(), deviceTree = DEVICE_TREE}) {
        this._ = gettext;
        this._systemActions = systemActions;
        this._dialog = null;
        this._item = null;
        this._notifyId = 0;
        this._retryId = 0;
        this._tries = 0;
        if (!hasBootloaderMode(deviceTree))
            return;
        this._attach();
    }

    // The quick settings build their indicators after asynchronous imports, so the menu may not exist yet at enable()
    // Gives up after 50 tries (10 s): another session mode or a shell that renames the item has no such menu.
    _attach() {
        this._retryId = 0;
        const menu = Main.panel.statusArea.quickSettings?._system?._systemItem?.menu;
        if (!menu) {
            if (++this._tries >= MAX_TRIES) {
                console.warn('Atoll: no power menu for Restart to Bootloader');
                return;
            }
            this._retryId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 200, () => {
                this._attach();
                return GLib.SOURCE_REMOVE;
            });
            return;
        }
        this._item = menu.addAction(this._('Restart to Bootloader…'), () => {
            Main.panel.closeQuickSettings();
            this._confirm();
        });
        // with the other power choices, above the separator that sets the session's own apart
        const separator = menu._getMenuItems().findIndex(i => i instanceof PopupMenu.PopupSeparatorMenuItem);
        if (separator >= 0)
            menu.moveMenuItem(this._item, separator);
        const sync = () => (this._item.visible = this._systemActions.can_restart);
        this._notifyId = this._systemActions.connect('notify::can-restart', sync);
        sync();
    }

    get item() {
        return this._item;
    }

    get dialog() {
        return this._dialog;
    }

    _confirm() {
        if (this._dialog)
            return;
        const dialog = new ModalDialog.ModalDialog({destroyOnClose: true});
        dialog.contentLayout.add_child(new Dialog.MessageDialogContent({
            title: this._('Restart to Bootloader'),
            description: this._('The phone restarts into its bootloader (fastboot mode), where it can be flashed ' +
                'from a computer. Unsaved work is lost.'),
        }));
        dialog.addButton({label: this._('Cancel'), action: () => dialog.close(), key: Clutter.KEY_Escape});
        dialog.addButton({
            label: this._('Restart'),
            default: true,
            action: () => {
                dialog.close();
                this._restart().catch(logError);
            },
        });
        dialog.connect('closed', () => {
            if (this._dialog === dialog)
                this._dialog = null;
        });
        this._dialog = dialog;
        dialog.open();
    }

    async _restart() {
        try {
            await logind('SetRebootParameter', '(s)', [MODE]);
            await logind('Reboot', '(b)', [false]);
        } catch (e) {
            // a parameter left set would send the next, ordinary restart to the bootloader as well
            await logind('SetRebootParameter', '(s)', ['']).catch(() => {});
            Main.notifyError(this._('Could not restart'), e.message);
        }
    }

    destroy() {
        if (this._retryId)
            GLib.source_remove(this._retryId);
        this._retryId = 0;
        if (this._notifyId)
            this._systemActions.disconnect(this._notifyId);
        this._notifyId = 0;
        this._dialog?.close();
        this._dialog = null;
        this._item?.destroy();
        this._item = null;
    }
}
