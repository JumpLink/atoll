// What Priel's PrielKeyboardInset reads (JumpLink/priel#8, docs/design/keyboard-inset.md): `vibeos.Shell` on the session
// bus, at /vibeos/Shell, with the property KeyboardOverlap and the signal KeyboardMotion, for a window whose desktop file
// says X-Vibeos-Keyboard=overlay. In VibeOS that is extension/service.js, which Atoll does not run (shell@vibeos stays
// off, and it brings the whole phone look); this is the keyboard's part of it and nothing else, so an app that works
// with VibeOS's shell works in Atoll unchanged (JumpLink/atoll#1).
//
// The slides themselves, keyboard/motion.js, are VibeOS's (pulpoff/vibeos#58) and imported from the installed
// shell@vibeos, not copied. Without that file (a VibeOS before #58) the interface has KeyboardOverlap only, and Priel
// takes each change as a jump, as it does for VibeOS before #58. The interface XML below is service.js's for these two
// members; atoll/tests/keyboard-motion.sh compares the two when it has VibeOS's.
import Gio from 'gi://Gio';
import GioUnix from 'gi://GioUnix';
import GLib from 'gi://GLib';
import Shell from 'gi://Shell';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {Keyboard} from 'resource:///org/gnome/shell/ui/keyboard.js';

export const BUS_NAME = 'vibeos.Shell';
export const OBJECT_PATH = '/vibeos/Shell';

const OVERLAP_XML = `
    <property name="KeyboardOverlap" type="u" access="read"/>`;
const MOTION_XML = `
    <signal name="KeyboardMotion">
      <arg type="i" name="from"/>
      <arg type="i" name="to"/>
      <arg type="x" name="start"/>
      <arg type="u" name="duration"/>
      <arg type="s" name="curve"/>
    </signal>`;

export const interfaceXml = withMotion => `<node>
  <interface name="vibeos.Shell">${OVERLAP_XML}${withMotion ? MOTION_XML : ''}
  </interface>
</node>`;

// extension/keyboard/keyboard.js's keyboardOverlays(), which pulls in the whole VibeOS keyboard
function keyboardOverlays(window) {
    const app = window ? Shell.WindowTracker.get_default().get_window_app(window) : null;
    const info = app?.get_app_info();
    return info instanceof GioUnix.DesktopAppInfo && info.has_key('X-Vibeos-Keyboard') &&
        info.get_string('X-Vibeos-Keyboard') === 'overlay';
}

export class KeyboardShell {
    // Motion: VibeOS's keyboard/motion.js module, or null
    constructor(Motion) {
        this._overlap = 0;
        this._sizedKeyboard = null;
        this._sizedWindow = null;
        this._motion = null;
        // GNOME Shell Mobile's keyboard fits a maximized window above the keys (patches/gnome-shell/0003 of VibeOS), so
        // the window ends where the keys begin and there is nothing for an overlay app to make room for (CI, 2026-12-08:
        // KeyboardOverlap 0 with the keys up). VibeOS's own keyboard leaves such a window as it is (keyboard.js
        // _animateWindow); here the stock one does, for the apps that say overlay and for no other.
        this._animateWindow = Keyboard.prototype._animateWindow;
        const original = this._animateWindow;
        Keyboard.prototype._animateWindow = function (window, show) {
            if (window && !window.__keyboardMoved && keyboardOverlays(window))
                return undefined;
            return original.call(this, window, show);
        };
        Main.keyboard.connectObject('visibility-changed', () => this._updateOverlap(), this);
        global.display.connectObject('notify::focus-window', () => this._updateOverlap(), this);
        this._impl = Gio.DBusExportedObject.wrapJSObject(interfaceXml(!!Motion), this);
        this._impl.export(Gio.DBus.session, OBJECT_PATH);
        if (Motion) {
            this._motion = new Motion.KeyboardMotion((...motion) =>
                this._impl.emit_signal('KeyboardMotion', new GLib.Variant('(iixus)', motion)));
        }
        this._nameId = Gio.bus_own_name(Gio.BusType.SESSION, BUS_NAME, Gio.BusNameOwnerFlags.REPLACE, null, null, null);
    }

    get KeyboardOverlap() {
        return this._overlap;
    }

    // service.js's _updateOverlap: the keys' top edge against the bottom of the window in front, measured again
    // whenever the keyboard's height or that window's size or place change (a turn of the screen)
    _updateOverlap() {
        const keyboard = Main.keyboard._keyboard ?? null;
        if (keyboard !== this._sizedKeyboard) {
            this._sizedKeyboard?.disconnectObject(this);
            this._sizedKeyboard = keyboard;
            keyboard?.connectObject('notify::height', () => this._updateOverlap(), 'destroy', () => {
                this._sizedKeyboard = null;
            }, this);
        }
        const window = global.display.focus_window;
        if (window !== this._sizedWindow) {
            this._sizedWindow?.disconnectObject(this);
            this._sizedWindow = window;
            window?.connectObject('size-changed', () => this._updateOverlap(),
                'position-changed', () => this._updateOverlap(), 'unmanaged', () => {
                    this._sizedWindow = null;
                }, this);
        }
        let overlap = 0;
        const monitor = Main.layoutManager.keyboardMonitor;
        if (Main.keyboard.visible && keyboard && monitor && window && keyboardOverlays(window)) {
            const top = monitor.y + monitor.height - keyboard.height;
            const frame = window.get_frame_rect();
            overlap = Math.max(0, Math.round(frame.y + frame.height - top));
        }
        if (overlap === this._overlap)
            return;
        this._overlap = overlap;
        this._impl.emit_property_changed('KeyboardOverlap', GLib.Variant.new_uint32(overlap));
    }

    destroy() {
        Main.keyboard.disconnectObject(this);
        global.display.disconnectObject(this);
        this._sizedKeyboard?.disconnectObject(this);
        this._sizedWindow?.disconnectObject(this);
        this._motion?.destroy();
        Keyboard.prototype._animateWindow = this._animateWindow;
        Gio.bus_unown_name(this._nameId);
        this._impl.unexport();
    }
}
