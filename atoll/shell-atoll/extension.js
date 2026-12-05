// Atoll's shell extension: GNOME Shell Mobile keeps its own UI, and this extension adds the phone functions of
// VibeOS's extension, imported from where gnome-shell-extension-vibeos installs it: shell@vibeos next to this
// extension's own directory (/usr/share/gnome-shell/extensions; a test's copy has its own). VibeOS's extension itself stays
// disabled; nothing of it is patched or copied, so every VibeOS update arrives as it is.
//
// Measured on a OnePlus 6T under gnome-shell-mobile 51.1.mobile.22 (2026-12-04): an extension can import these
// modules by file URL. Each import is a module instance of its own, so with VibeOS's extension running too, a module
// that registers a GObject class fails ("Type name Gjs_shell_vibeos_cutout_Cutout is already registered"). The two
// extensions are never enabled together.
import GLib from 'gi://GLib';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';

// the modules that need nothing of VibeOS's look; see docs/projects/vibeos-fork.md in werkstatt
const MODULES = {
    cutout: 'cutout.js',
    displaychange: 'displaychange.js',
};

export default class AtollExtension extends Extension {
    async enable() {
        this._parts = [];
        this._enabled = true;
        const VIBEOS = this.dir.get_parent().get_child('shell@vibeos').get_uri();
        let m;
        try {
            m = Object.fromEntries(await Promise.all(Object.entries(MODULES)
                .map(async ([name, file]) => [name, await import(`${VIBEOS}/${file}`)])));
        } catch (e) {
            console.error(`Atoll: cannot import VibeOS's modules from ${VIBEOS}: ${e}`);
            return;
        }
        // disable() may have run while the imports were pending
        if (!this._enabled)
            return;
        // the shell's "Keep these display settings?" on the built-in panel, where a finger can answer it
        this._parts.push(new m.displaychange.DisplayChangeOnPanel());
        // the camera hole, for apps to keep clear of
        this._parts.push(new m.cutout.Cutout());
        console.log(`Atoll: ${this._parts.length} VibeOS modules running (${GLib.get_monotonic_time()})`);
    }

    disable() {
        this._enabled = false;
        for (const part of this._parts?.reverse() ?? [])
            part.destroy();
        this._parts = [];
    }
}
