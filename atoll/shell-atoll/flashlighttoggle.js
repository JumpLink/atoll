// The flashlight's tile (flashlight.js decides what it shows and what a tap does): GNOME's own QuickToggle in the quick
// settings, with a symbolic icon of the icon theme (Adwaita has no torch icon; the sun is the nearest).
import {QuickToggle, SystemIndicator} from 'resource:///org/gnome/shell/ui/quickSettings.js';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

export class FlashlightToggle {
    // @onTap: called on a tap; @gettext: the extension's
    constructor(onTap, gettext) {
        this._toggle = new QuickToggle({title: gettext('Flashlight'), iconName: 'weather-clear-symbolic',
            toggleMode: true});
        this._toggle.connect('clicked', () => onTap());
        this._indicator = new SystemIndicator();
        this._indicator.quickSettingsItems.push(this._toggle);
        Main.panel.statusArea.quickSettings.addExternalIndicator(this._indicator);
    }

    // 'on', 'off' or 'unavailable' (shown, and does not answer a tap)
    setState(state) {
        this._toggle.checked = state === 'on';
        this._toggle.reactive = state !== 'unavailable';
        this._toggle.opacity = state === 'unavailable' ? 128 : 255;
    }

    destroy() {
        this._indicator.quickSettingsItems.forEach(item => item.destroy());
        this._indicator.destroy();
    }
}
