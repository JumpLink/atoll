// The volume keys' grabs, made to report the keys' releases. gnome-settings-daemon grabs the keys through the shell's
// D-Bus service (GrabAccelerators) without asking for their releases, since it acts on a press only, and mutter tells
// of a release only to a grab made with TRIGGER_RELEASE: the shell was never told that a volume key was let go, and
// chord.js took volume up as held from its first press on. The next press of the power key, however short, then opened
// the power menu (owner, 11-28: "even a short click opens the menu"). Here every grab of a volume key is made with
// TRIGGER_RELEASE: those made from now on, and those made before (ungrabbed and grabbed again for the same client and
// action modes, under a new action that gnome-settings-daemon is not told of, which only volume.js acts on: it takes
// every press of the keys). `released` holds the grabs that report releases; only their presses make a chord.
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

const VOLUME = /^(<[^>]+>)*XF86Audio(Raise|Lower)Volume$/;
// the keys' XKB keycodes (evdev KEY_VOLUMEDOWN 114 and KEY_VOLUMEUP 115, + 8), to find a grab of them without a press
const KEYCODES = [[122, 'XF86AudioLowerVolume'], [123, 'XF86AudioRaiseVolume']];

export class VolumeGrabs {
    // @dbus: Main.shellDBusService
    constructor(dbus) {
        this._dbus = dbus;
        this.released = new Set();
        this._own = dbus._grabAcceleratorForSender;
        this._wrapped = (accelerator, modeFlags, grabFlags, sender) => {
            const volume = VOLUME.test(accelerator);
            const action = this._own.call(dbus, accelerator, modeFlags,
                volume ? grabFlags | Meta.KeyBindingFlags.TRIGGER_RELEASE : grabFlags, sender);
            if (volume && action !== Meta.KeyBindingAction.NONE)
                this.released.add(action);
            return action;
        };
        dbus._grabAcceleratorForSender = this._wrapped;

        for (const [keycode, accelerator] of KEYCODES) {
            const action = global.display.get_keybinding_action(keycode, 0);
            const sender = action ? dbus._grabbedAccelerators.get(action) : undefined;
            if (!sender || this.released.has(action))
                continue;
            const modes = Main.wm._allowedKeybindings[Meta.external_binding_name_for_action(action)] ??
                Shell.ActionMode.ALL;
            if (!dbus._ungrabAccelerator(action) ||
                dbus._grabAcceleratorForSender(accelerator, modes, Meta.KeyBindingFlags.NONE, sender) ===
                    Meta.KeyBindingAction.NONE)
                log(`vibeos: ${accelerator}: its grab could not be made again to report releases`);
        }
    }

    // the grabs stay as they are, each still its client's
    destroy() {
        if (this._dbus._grabAcceleratorForSender === this._wrapped)
            this._dbus._grabAcceleratorForSender = this._own;
    }
}
