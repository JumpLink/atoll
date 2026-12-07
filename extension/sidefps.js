// A fingerprint sensor in the power key (the POCO X3's) is touched with the key, and a press of the key while a
// fingerprint is being set up would turn the screen off under the finger. While an app sets one up (vibeos.Shell
// FingerprintEnrolling, service.js: Settings' Fingerprint) and its window is in front, a short press of the key turns
// nothing off, as Android's does while it enrols (SideFpsEventHandler, STATE_ENROLLING): it shows Android's
// SideFpsToast at the bottom of the screen, "To end setup, turn off screen" and Turn off, for 3 s
// (config_sideFpsToastTimeout), and the setup goes on under it. Another press while it shows keeps it 3 s more; Turn
// off turns the screen off; the screen going off for any other reason, or the setup ending, takes it away.
import Clutter from 'gi://Clutter';
import GLib from 'gi://GLib';
import Pango from 'gi://Pango';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

import {_} from './l10n.js';
import {cogl, font} from './palette.js';
import {overWindows} from './scanout.js';
import {dp} from './units.js';

// AOSP 15 core/res: config_sideFpsToastTimeout
const SHOWN_MS = 3000;
// layout/side_fps_toast.xml, dp: a row at least 350 wide, the words (weight 6, 20 in from the left, 10 under them) and
// the button (weight 3, 10 under it) 5 apart, their baselines on a line (a LinearLayout's baselineAligned); the button a
// borderless one, 48 high, its word centred in it
const MIN_WIDTH = 350;
const TEXT_LEFT = 20;
const PAD_BOTTOM = 10;
const GAP = 5;
const TEXT_WEIGHT = 6;
const BUTTON_WEIGHT = 3;
const BUTTON_H = 48;
const SIDE_MARGIN = 5;
// the window's gravity is the bottom: over the gesture bar, as a dialog's window keeps clear of it
const FROM_BOTTOM = 24;
// values-night/colors.xml (the shell is dark): side_fps_toast_background, side_fps_text_color, side_fps_button_color
const BACKGROUND = [0x2e, 0x31, 0x32];
const TEXT = [0xef, 0xf1, 0xf2];
const BUTTON = [0x33, 0xb9, 0xdb];

function text(str, sizeSp, wght, colour, params = {}) {
    return new Clutter.Text({text: str, font_name: font(sizeSp, wght), color: cogl(colour), ...params});
}

// the first line's baseline in @t, px from its top
const baseline = t => t.get_layout().get_baseline() / Pango.SCALE;

export class SideFps {
    // service: service.js's Service (fingerprintEnrolling, enrollingChanged); power: power.js's Power
    constructor({service, power}) {
        this._service = service;
        this._power = power;
        this._hideId = 0;
        this.actor = new St.Widget({name: 'vibeosSideFpsToast', reactive: true, visible: false,
            style: `background-color: rgb(${BACKGROUND.join(', ')});`});
        // android: Framework fp_power_button_enrollment_title
        this._text = text(_('To end setup, turn off screen'), 14, 400, TEXT,
            {line_wrap: true, line_wrap_mode: Pango.WrapMode.WORD_CHAR});
        this.actor.add_child(this._text);
        // android: Framework fp_power_button_enrollment_button_text
        const label = _('Turn off');
        this._label = text(label, 14, 500, BUTTON, {line_wrap: false, x_align: Clutter.ActorAlign.CENTER,
            y_align: Clutter.ActorAlign.CENTER});
        this._button = new St.Button({reactive: true, can_focus: true, accessible_name: label,
            child: new St.Bin({child: this._label}), style: 'padding: 0;'});
        this._button.connect('clicked', () => this._turnOff());
        this.actor.add_child(this._button);
        // over the windows, Settings' among them
        Main.layoutManager.addTopChrome(this.actor);
        overWindows(this.actor);
        power.takeShortPress = () => this._take();
        this._powerId = power.connect('state-changed', () => {
            if (!power.interactive)
                this.hide();
        });
        service.enrollingChanged = () => {
            if (!service.fingerprintEnrolling)
                this.hide();
        };
    }

    get showing() {
        return this.actor.visible;
    }

    // a short press of the power key that would turn the screen off: taken while a fingerprint is set up in front
    _take() {
        if (!this._service.fingerprintEnrolling || !this._power.interactive)
            return false;
        console.log('vibeos: power key pressed while a fingerprint is set up: the screen stays on');
        this._show();
        return true;
    }

    _show() {
        this._layout();
        this.actor.show();
        if (this._hideId)
            GLib.source_remove(this._hideId);
        this._hideId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, SHOWN_MS, () => {
            this._hideId = 0;
            this.hide();
            return GLib.SOURCE_REMOVE;
        });
    }

    hide() {
        if (this._hideId)
            GLib.source_remove(this._hideId);
        this._hideId = 0;
        this.actor.hide();
    }

    _turnOff() {
        this.hide();
        this._power.goToSleep('power');
    }

    _layout() {
        const monitor = Main.layoutManager.primaryMonitor;
        if (!monitor)
            return;
        const width = Math.min(dp(MIN_WIDTH), monitor.width - 2 * dp(SIDE_MARGIN));
        const share = (width - dp(GAP)) / (TEXT_WEIGHT + BUTTON_WEIGHT);
        const textWidth = share * TEXT_WEIGHT - dp(TEXT_LEFT);
        const buttonWidth = share * BUTTON_WEIGHT;
        this._text.width = Math.round(textWidth);
        this._button.set_size(Math.round(buttonWidth), Math.round(dp(BUTTON_H)));
        const [, labelH] = this._label.get_preferred_height(-1);
        const labelTop = (dp(BUTTON_H) - labelH) / 2;
        // the words' first baseline on the button word's: the words come down, or the button does
        const shift = labelTop + baseline(this._label) - baseline(this._text);
        const textTop = Math.max(0, shift);
        const buttonTop = Math.max(0, -shift);
        const [, textH] = this._text.get_preferred_height(textWidth);
        const height = Math.max(textTop + textH, buttonTop + dp(BUTTON_H)) + dp(PAD_BOTTOM);
        this._text.set_position(Math.round(dp(TEXT_LEFT)), Math.round(textTop));
        this._button.set_position(Math.round(width - buttonWidth), Math.round(buttonTop));
        this.actor.set_size(Math.round(width), Math.round(height));
        this.actor.set_position(Math.round(monitor.x + (monitor.width - width) / 2),
            Math.round(monitor.y + monitor.height - dp(FROM_BOTTOM) - height));
    }

    destroy() {
        this.hide();
        if (this._power.takeShortPress)
            this._power.takeShortPress = null;
        this._power.disconnect(this._powerId);
        this._service.enrollingChanged = null;
        this.actor.destroy();
    }
}
