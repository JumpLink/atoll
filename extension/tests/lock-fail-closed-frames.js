// lock-fail-closed-frames.js: every frame the shell paints, from its first, and what it showed. lock-fail-closed.sh
// puts it in its copy of the extension, imported by extension.js before anything else, so that the recording starts as
// the extension loads, before the shell can show its stage (with lockedStartup, patches/gnome-shell/0006, it never
// shows it sooner; without it, unless 15 s pass first): an automation script is imported later, and a busy (emulated)
// shell can have shown its stage by then. lock-fail-closed.js imports it too, its own copy beside it: the record and
// the test's start are in globalThis, the first copy's, so both see the same.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Shell from 'gi://Shell';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

const CASE = GLib.getenv('LOCK_CASE') ?? 'normal';
const SHOTS = GLib.getenv('LOCK_SHOTS_DIR');
const UUID = 'shell@vibeos';

const state = globalThis.lockFailClosed ??= {
    t0: GLib.get_monotonic_time(),
    frames: {all: 0, cover: 0, lock: 0, open: 0, ungrabbed: 0, first: null, firstOpen: null, lockFirst: null,
        unlocking: false},
    lastShown: null,
    // the stage was shown before the recording started: frames went unseen
    stageShownFirst: !!Main.layoutManager._stageShown,
    recording: false,
};
export const frames = state.frames;
export const stageShownFirst = () => state.stageShownFirst;

export const say = (...a) => print('TEST', ...a);
export const at = () => `${((GLib.get_monotonic_time() - state.t0) / 1e6).toFixed(1)} s`;
export const extension = () => Main.extensionManager?.lookup(UUID) ?? null;
export const ext = () => extension()?.stateObj ?? null;
export const keyguard = () => ext()?._keyguard ?? null;
export const cover = () => global.stage.get_children().find(a => a.name === 'vibeosStartCover') ?? null;

// the cover over everything: the stage's last child, mapped, opaque, over the whole stage
export function coverShowing() {
    const c = cover();
    return !!c && c === global.stage.get_last_child() && c.mapped && c.opacity === 255 && c.x <= 0 && c.y <= 0 &&
        c.width >= global.stage.width && c.height >= global.stage.height;
}
export const lockShowing = () => !!keyguard()?.showing && !!keyguard().actor.mapped && !keyguard().occludedBy;
// the grab is the cover's or the lock screen's
function grabbed() {
    const grab = global.stage.get_grab_actor();
    if (!grab)
        return false;
    if (grab === cover())
        return true;
    const k = keyguard()?.actor;
    return !!k && (grab === k || k.contains(grab));
}

export async function shot(name) {
    const stream = Gio.File.new_for_path(`${SHOTS}/${CASE}-${name}.png`)
        .replace(null, false, Gio.FileCreateFlags.NONE, null);
    await new Promise(resolve => new Shell.Screenshot().screenshot(false, stream, (o, res) => {
        try {
            o.screenshot_finish(res);
        } catch (e) {
            say('INFO', 'no picture', name, e.message);
        }
        stream.close(null);
        resolve();
    }));
}

function onFrame() {
    if (frames.unlocking)
        return;
    frames.all++;
    const c = coverShowing(), l = lockShowing();
    const shown = c ? 'cover' : l ? 'lock screen' : 'other';
    if (frames.all === 1) {
        frames.first = `${shown} at ${at()}`;
        say('INFO', `first frame: ${frames.first} (the startup ${Main.layoutManager._startupHeld ? '' : 'not '}held)`);
    }
    if (shown !== state.lastShown) {
        say('INFO', `${at()}: frame ${frames.all} shows ${shown}`);
        const name = `frame${frames.all}-${shown.replace(' ', '-')}`;
        GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
            shot(name);
            return GLib.SOURCE_REMOVE;
        });
        state.lastShown = shown;
    }
    if (c)
        frames.cover++;
    else if (l)
        frames.lock++;
    if (l && !frames.lockFirst)
        frames.lockFirst = at();
    if (!c && !l) {
        frames.open++;
        frames.firstOpen ??= `frame ${frames.all} at ${at()}`;
    }
    if ((c || l) && !grabbed())
        frames.ungrabbed++;
}

if (!state.recording) {
    state.recording = true;
    global.stage.connect('after-paint', () => onFrame());
}
