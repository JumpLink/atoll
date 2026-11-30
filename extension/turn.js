// A turn of the panel as Android turns its screen: the picture from before the turn stays on the glass, still,
// while the panel turns under it and the launcher and the app in front lay themselves out at the new size; then it
// swings on to the new upright and fades out, quickly (the owner: "a fade in / out", "but it should be quick").
//
// Without it a turn showed whatever the windows had at the old size on the turned screen for a quarter of a second:
// on the Xiaomi Pad 5 (2026-11-26, 51 turns) mutter drew one or two frames after the turn and then none for 225 ms
// (median; 142-483), while the launcher made its new swapchain (191 ms after the turn) and the browser laid its page
// out again (300-700 ms: cut at the side, black below). The owner: "it shows broken image than redraws".
import Clutter from 'gi://Clutter';
import GLib from 'gi://GLib';
import Graphene from 'gi://Graphene';
import Mtk from 'gi://Mtk';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

// the longest the picture waits for the windows at the new size before it goes anyway (a page that takes longer
// finishes under the fade)
const READY_TIMEOUT_MS = 500;
// frames painted with every window at the new size before the picture goes: the first may still show an old buffer
const READY_FRAMES = 2;
// the turn's own monitors-changed, at most this long after mutter answered the turn
const MONITORS_TIMEOUT_MS = 1500;
// the swing to the new upright and the fade: quick
const OUT_MS = 180;

let current = null;     // the cover over a turn now
let testHoldMs = 0;     // tests: the picture held still this long, whatever the windows do

// tests (a rig's Eval, through import() of this module): hold the picture still for @ms before it goes; 0: as normal
export function setTestHold(ms) {
    testHoldMs = ms;
}

// The angle (degrees, Clutter's: clockwise on the screen) that keeps a picture taken at transform @from where it was
// on the glass once the panel is at transform @to. MtkMonitorTransform n turns the picture n quarters
// anticlockwise on the panel.
export function stillAngle(from, to) {
    const quarters = ((to - from) % 4 + 4) % 4;
    return [0, 90, 180, -90][quarters];
}

// The turn's monitors-changed: watched from before the turn is asked for (it comes before mutter's answer), and
// waited for at most MONITORS_TIMEOUT_MS after the answer. @changed runs in the signal's handler, before the stage
// can paint a frame of the turned screen.
function watchMonitors(changed) {
    let seen = false;
    let wake = null;
    const id = Main.layoutManager.connect('monitors-changed', () => {
        if (!seen)
            changed();
        seen = true;
        wake?.();
    });
    const wait = () => new Promise(resolve => {
        if (seen) {
            resolve(true);
            return;
        }
        const timeoutId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, MONITORS_TIMEOUT_MS, () => {
            wake = null;
            resolve(false);
            return GLib.SOURCE_REMOVE;
        });
        wake = () => {
            wake = null;
            GLib.source_remove(timeoutId);
            resolve(true);
        };
    });
    return {wait, stop: () => Main.layoutManager.disconnect(id)};
}

// Every window in @windows the way the screen now is (wider than tall when it is), and READY_FRAMES painted since;
// or READY_TIMEOUT_MS
function windowsReady(windows, wide) {
    return new Promise(resolve => {
        let painted = 0;
        let paintId = 0;
        const ready = () => windows.every(win => {
            const rect = win.get_frame_rect();
            return !rect.width || !rect.height || rect.width > rect.height === wide;
        });
        const finish = waited => {
            global.stage.disconnect(paintId);
            GLib.source_remove(timeoutId);
            resolve(waited);
        };
        const timeoutId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, READY_TIMEOUT_MS, () => {
            global.stage.disconnect(paintId);
            resolve(false);
            return GLib.SOURCE_REMOVE;
        });
        paintId = global.stage.connect('after-paint', () => {
            if (ready() && ++painted >= READY_FRAMES) {
                finish(true);
                return;
            }
            global.stage.queue_redraw();
        });
        global.stage.queue_redraw();
    });
}

// The picture of the screen now, as an actor over everything; null if it cannot be taken
function cover(monitor) {
    try {
        const rect = new Mtk.Rectangle({x: monitor.x, y: monitor.y, width: monitor.width, height: monitor.height});
        const content = global.stage.paint_to_content(rect, monitor.geometry_scale, null,
            Clutter.PaintFlag.NO_CURSORS);
        const actor = new Clutter.Actor({
            content, x: monitor.x, y: monitor.y, width: monitor.width, height: monitor.height,
            pivot_point: new Graphene.Point({x: 0.5, y: 0.5}), reactive: false,
        });
        global.stage.add_child(actor);
        global.stage.set_child_above_sibling(actor, null);
        return actor;
    } catch (e) {
        logError(e, 'vibeos: turn: the picture of the screen');
        return null;
    }
}

function drop(actor) {
    actor.remove_all_transitions();
    actor.destroy();
}

// Turn the panel with @apply (a promise: mutter's new monitor config) from transform @from to @to under a picture of
// the screen, which goes once @windows (the launcher's, the app in front) are laid out the new way round.
// Resolves when the turn is applied; the picture finishes on its own.
export async function coveredTurn(apply, from, to, windows = []) {
    const monitors = Main.layoutManager.monitors;
    if (current) {
        drop(current);
        current = null;
    }
    const actor = monitors.length === 1 && from !== to ? cover(monitors[0]) : null;
    if (!actor) {
        await apply();
        return;
    }
    current = actor;
    const t0 = GLib.get_monotonic_time();
    // The panel turned under the picture: the picture back where it was on the glass, in the same handler that tells
    // the shell of the turn. Done once the answer was in, the stage painted a frame of the turned screen with the
    // picture still at the old way round in a corner (seen on the dev rig, 2026-11-26).
    let t1 = 0;
    const monitorsWatch = watchMonitors(() => {
        if (current !== actor)
            return;
        const monitor = Main.layoutManager.primaryMonitor;
        actor.set_position(monitor.x + (monitor.width - actor.width) / 2,
            monitor.y + (monitor.height - actor.height) / 2);
        actor.rotation_angle_z = stillAngle(from, to);
        t1 = GLib.get_monotonic_time();
    });
    let turned;
    try {
        await apply();
        turned = await monitorsWatch.wait();
    } catch (e) {
        if (current === actor)
            current = null;
        drop(actor);
        throw e;
    } finally {
        monitorsWatch.stop();
    }
    if (current !== actor)
        return;
    if (!turned) {
        // no turn after all (another config won meanwhile): the picture goes as it is
        console.log(`vibeos: turn: t${from} to t${to}: monitors changed NOT seen in ${
            Math.round((GLib.get_monotonic_time() - t0) / 1000)} ms`);
        current = null;
        actor.ease({opacity: 0, duration: OUT_MS, mode: Clutter.AnimationMode.EASE_OUT_CUBIC,
            onStopped: () => actor.destroy()});
        return;
    }
    const monitor = Main.layoutManager.primaryMonitor;
    const held = testHoldMs ? new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, testHoldMs, () => {
        resolve(false);
        return GLib.SOURCE_REMOVE;
    })) : windowsReady(windows, monitor.width > monitor.height);
    held.then(ready => {
        if (current !== actor)
            return;
        const t2 = GLib.get_monotonic_time();
        console.log(`vibeos: turn: t${from} to t${to}: monitors changed after ${Math.round((t1 - t0) / 1000)} ms, ${
            ready ? 'windows ready' : 'gave up waiting'} after ${Math.round((t2 - t1) / 1000)} ms more`);
        // On to the new upright, fading, at its own size, as Android swings its picture: a wallpaper made of square
        // layers cut about their middle (the solar system's) shows the same at either shape, so its picture lands on
        // the launcher's new one, planet on planet
        actor.ease({
            rotation_angle_z: 0, opacity: 0,
            duration: OUT_MS, mode: Clutter.AnimationMode.EASE_OUT_CUBIC,
            onStopped: () => {
                if (current === actor)
                    current = null;
                actor.destroy();
            },
        });
    });
}

// the extension going away mid-turn
export function dropCover() {
    if (current)
        drop(current);
    current = null;
}
