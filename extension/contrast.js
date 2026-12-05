// Accessibility's High contrast in the shell: org.gnome.desktop.a11y.interface high-contrast, which Settings'
// "High contrast" switch writes. GNOME Shell's own stylesheet already follows it (main.js loads its high-contrast
// variant: the polkit and system dialogs); this switches the colours the extension draws with (palette.js
// setHighContrast) and has everything that shows them take them at once, as the theme's do (theme.js colorsChanged).
import Gio from 'gi://Gio';

import * as Signals from 'resource:///org/gnome/shell/misc/signals.js';

import {setHighContrast} from './palette.js';
import {colorsChanged} from './theme.js';

const SCHEMA = 'org.gnome.desktop.a11y.interface';
const KEY = 'high-contrast';

export class HighContrast extends Signals.EventEmitter {
    constructor() {
        super();
        const schema = Gio.SettingsSchemaSource.get_default()?.lookup(SCHEMA, true);
        if (!schema?.has_key(KEY))
            return;
        this._settings = new Gio.Settings({settings_schema: schema});
        this._settings.connectObject(`changed::${KEY}`, () => this._sync(), this);
        this._sync();
    }

    _sync() {
        if (!setHighContrast(this._settings.get_boolean(KEY)))
            return;
        colorsChanged();
        this.emit('changed');
    }

    destroy() {
        this._settings?.disconnectObject(this);
        setHighContrast(false);
    }
}
