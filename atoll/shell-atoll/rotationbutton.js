// The rotation suggestion's button (rotationsuggestion.js decides when, where and what a tap does): Adwaita's own round
// icon-button of the shell's stylesheet with a symbolic icon of the icon theme, turning the way the screen will turn
// (clockwise: rotate-right). It sits over the windows in the shell's top chrome and fades in and out.
import Clutter from 'gi://Clutter';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

import {buttonPosition} from './rotationsuggestion.js';

const FADE_IN_MS = 200;
const FADE_OUT_MS = 300;

export class RotationButton {
    // @onTap: called on a tap; @gettext: the extension's
    constructor(onTap, gettext) {
        this.actor = new St.Button({
            style_class: 'icon-button', reactive: true, can_focus: false, track_hover: false,
            accessible_name: gettext('Rotate screen'),
            child: new St.Icon({icon_name: 'object-rotate-right-symbolic'}),
            visible: false, opacity: 0,
        });
        this.actor.connect('clicked', () => onTap());
        Main.layoutManager.addTopChrome(this.actor);
    }

    // In @corner (TOP_LEFT ... BOTTOM_LEFT) of the screen, turning the content by @angle degrees (clockwise: positive)
    show(corner, angle) {
        this.actor.child.icon_name = angle < 0 ? 'object-rotate-left-symbolic' : 'object-rotate-right-symbolic';
        this.actor.remove_all_transitions();
        this.actor.show();
        const [, width] = this.actor.get_preferred_width(-1);
        const [x, y] = buttonPosition(corner, Main.layoutManager.primaryMonitor, width);
        this.actor.set_position(Math.round(x), Math.round(y));
        this.actor.ease({opacity: 255, duration: FADE_IN_MS, mode: Clutter.AnimationMode.EASE_OUT_QUAD});
    }

    hide(fade) {
        this.actor.remove_all_transitions();
        if (!this.actor.visible)
            return;
        if (!fade) {
            this.actor.opacity = 0;
            this.actor.hide();
            return;
        }
        this.actor.ease({opacity: 0, duration: FADE_OUT_MS, mode: Clutter.AnimationMode.EASE_IN_QUAD,
            onComplete: () => this.actor.hide()});
    }

    destroy() {
        this.actor.remove_all_transitions();
        Main.layoutManager.removeChrome(this.actor);
        this.actor.destroy();
    }
}
