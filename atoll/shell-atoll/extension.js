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

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {ControlsState} from 'resource:///org/gnome/shell/ui/overviewControls.js';
import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';

import {KeyboardShell} from './keyboardshell.js';

// the modules that need nothing of VibeOS's look; see docs/projects/vibeos-fork.md in werkstatt
const MODULES = {
    componentsync: 'componentsync.js',
    cutout: 'cutout.js',
    displaychange: 'displaychange.js',
};

// The session starts on GNOME's lock screen: GDM logs the owner in automatically, and without this the phone came up
// unlocked (measured on the 6T, 2026-12-05). The stage stays hidden (holdStartup(), patches/gnome-shell/0004) until the
// lock screen is up; the atoll mode's lockedStartup (0006) never shows it otherwise, and ends the session when the
// lock screen did not come up within 120 s. Only at startup: the extension stays enabled on the lock screen
// (session-modes), so it is not enabled again by an unlock. holdStartup() returns the release; lockAtStartup(release)
// locks and releases the hold once the lock screen is shown.
function holdAtStartup() {
    if (!Main.layoutManager._startingUp)
        return null;
    return Main.layoutManager.holdStartup?.() ?? (() => {});
}

function lockAtStartup(release) {
    // GNOME Shell has a lock screen only with GDM and systemd (LoginManager.canLock()): without one the hold stays
    if (!Main.screenShield) {
        console.error('Atoll: no lock screen to start on (no GDM?): the stage stays hidden');
        return;
    }
    if (Main.screenShield.locked) {
        release();
        return;
    }
    const id = Main.screenShield.connect('lock-screen-shown', () => {
        Main.screenShield.disconnect(id);
        release();
    });
    Main.screenShield.lock(false);
    console.log(`Atoll: locked at startup: ${Main.screenShield.locked}`);
}

// A held startup has no startup animation, so the overview's controls are first allocated when a gesture first shows
// the overview, and that gesture found none of the boxes it takes its distance from: from then on every swipe from the
// bottom edge logged "Invalid position" and a swipe up and back down left the overview over the app (the 6T's first
// Atoll session, 2026-12-05; atoll/tests/gestures.sh). The controls are laid out before the gesture reads them.
// fixed upstream in VibeOS: patches/gnome-shell/0010 (pulpoff/vibeos#56); remove once /opt/gnome-mobile carries it
function layOutBeforeOverviewGesture() {
    const controls = Main.overview._overview?.controls;
    if (!controls?.overviewGestureBegin || !controls.layoutManager?.getWorkspacesBoxForState)
        return null;
    const begin = controls.overviewGestureBegin;
    controls.overviewGestureBegin = function (...args) {
        if (!this.layoutManager.getWorkspacesBoxForState(ControlsState.HIDDEN))
            this.get_allocation_box();
        return begin.apply(this, args);
    };
    return () => delete controls.overviewGestureBegin;
}

export default class AtollExtension extends Extension {
    async enable() {
        this._parts = [];
        this._enabled = true;
        this._restoreOverviewGesture = layOutBeforeOverviewGesture();
        // locked first, before anything awaits: on a shell without holdStartup() a lock that came after the startup
        // animation had begun left that animation unfinished, and the startup never completed (Debian's gnome-shell
        // 51 in CI, 2026-12-06). Fails closed: locked even when nothing of VibeOS's can be imported
        const release = holdAtStartup();
        if (release)
            lockAtStartup(release);
        const VIBEOS = this.dir.get_parent().get_child('shell@vibeos').get_uri();
        const load = async names => Object.fromEntries(await Promise.all(names
            .map(async name => [name, await import(`${VIBEOS}/${MODULES[name]}`)])));
        // The shell's components kept to the session mode: GNOME Shell's ComponentManager left the
        // keyring's prompter on under the lock screen, and a session that starts locked had GNOME's standalone
        // gcr-prompter ask for the keyring's password in a window of its own, over the apps, with no keyboard
        // (measured on the 6T, 2026-12-05: two prompts after the automatic login). componentsync.js turns the
        // components the mode does not list off, has the shell's prompter (off: every prompt cancelled) own the name,
        // and ends a standalone prompter.
        try {
            const {componentsync} = await load(['componentsync']);
            if (this._enabled)
                this._parts.push(new componentsync.ComponentSync(Main.componentManager, Main.sessionMode));
        } catch (e) {
            console.error(`Atoll: the shell's components kept to the session mode: ${e}`);
        }
        // vibeos.Shell's keyboard members, for apps that make room for the keys themselves (JumpLink/atoll#1). The slides
        // are VibeOS's keyboard/motion.js (pulpoff/vibeos#58) where the installed shell@vibeos has it
        try {
            const motion = await import(`${VIBEOS}/keyboard/motion.js`).catch(e => {
                console.log(`Atoll: no keyboard slides from VibeOS (${e.message}): KeyboardOverlap only`);
                return null;
            });
            if (this._enabled)
                this._parts.push(new KeyboardShell(motion));
        } catch (e) {
            console.error(`Atoll: vibeos.Shell's keyboard members: ${e}`);
        }
        let m;
        try {
            m = await load(['cutout', 'displaychange']);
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
        this._restoreOverviewGesture?.();
        this._restoreOverviewGesture = null;
        for (const part of this._parts?.reverse() ?? [])
            part.destroy();
        this._parts = [];
    }
}
