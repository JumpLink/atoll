// gestures.sh's automation script, inside GNOME Shell Mobile started with --mode=atoll: GNOME Mobile's own touch
// gestures, with shell@atoll running, made with a virtual touchscreen of this shell's own over an app's window.
//
//   A  a swipe up from the bottom edge shows the overview (the app's window as a card)
//   B  in the overview, the window's card swiped up closes the window (logged, not counted: see below)
//   C  a slow swipe up from the bottom edge that ends lower than it began (the finger back down) leaves the app
//      shown, the overview hidden
//   D  two apps sit on two workspaces (dynamic workspaces on, as the phone's session has them), and a horizontal swipe
//      along the bottom edge changes the focused window
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

const DIR = GLib.path_get_dirname(GLib.filename_from_uri(import.meta.url)[0]);
const say = (...a) => console.log(['TEST', ...a].join(' '));
let failures = 0;
function check(name, ok, detail = '') {
    say(ok ? 'PASS' : 'FAIL', name, detail);
    if (!ok)
        failures++;
}
const sleep = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));
async function until(cond, ms) {
    const end = Date.now() + ms;
    while (Date.now() < end) {
        if (cond())
            return true;
        await sleep(100);
    }
    return cond();
}

let device = null;
const now = () => GLib.get_monotonic_time();
function touchscreen() {
    device ??= global.stage.context.get_backend().get_default_seat()
        .create_virtual_device(Clutter.InputDeviceType.TOUCHSCREEN_DEVICE);
    return device;
}
// one finger from FROM to TO over MS, through VIA if given
async function swipe(from, to, ms, via = null) {
    const path = via ? [from, via, to] : [from, to];
    touchscreen().notify_touch_down(now(), 0, ...from);
    const legMs = ms / (path.length - 1);
    for (let leg = 1; leg < path.length; leg++) {
        const [x0, y0] = path[leg - 1];
        const [x1, y1] = path[leg];
        const steps = Math.max(2, Math.round(legMs / 16));
        for (let i = 1; i <= steps; i++) {
            await sleep(16);
            touchscreen().notify_touch_motion(now(), 0, x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
        }
    }
    await sleep(16);
    touchscreen().notify_touch_up(now(), 0);
}

const windowTitled = title => global.display.list_all_windows().find(w => w.title === title);
const window = () => windowTitled('atoll-gestures');

function spawnClient(title = 'atoll-gestures') {
    const launcher = new Gio.SubprocessLauncher({
        flags: Gio.SubprocessFlags.STDIN_PIPE | Gio.SubprocessFlags.STDOUT_SILENCE,
    });
    // no portal answers on the test's bus (GTK waits for one), and the software renderer will do
    launcher.setenv('GDK_DEBUG', 'no-portals', true);
    launcher.setenv('GSK_RENDERER', 'cairo', true);
    launcher.setenv('GTK_A11Y', 'none', true);
    const proc = launcher.spawnv(['gjs', '-m', `${DIR}/gestures-client.js`, title]);
    // the app has quit already when B closed its window
    return {proc, quit: () => windowTitled(title) && proc.get_stdin_pipe().write_all(new TextEncoder().encode('quit\n'), null)};
}

let started = false;
export function init() {
    if (!Main.layoutManager._startingUp) {
        GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
            run().catch(e => {
                logError(e);
                Meta.exit(Meta.ExitCode.ERROR);
            });
            return GLib.SOURCE_REMOVE;
        });
    }
    GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, 300, () => {
        if (!started) {
            say('FAIL', 'the startup never completed');
            Meta.exit(Meta.ExitCode.ERROR);
        }
        return GLib.SOURCE_REMOVE;
    });
}

export async function run() {
    if (started)
        return;
    started = true;
    Main.screenShield.deactivate(false);
    await until(() => !Main.screenShield.locked && Main.sessionMode.currentMode === 'atoll', 30000);
    const withAtoll = Main.sessionMode.enabledExtensions.includes('shell@atoll');
    const running = () => Main.extensionManager.lookup('shell@atoll')?.stateObj?._started === true;
    if (withAtoll)
        await until(running, 30000);
    check(`unlocked, ${withAtoll ? 'shell@atoll running' : 'no extension'}`, !Main.screenShield.locked &&
        (!withAtoll || running()));

    const client = spawnClient();
    await until(() => window()?.get_compositor_private()?.mapped, 120000);
    Main.overview.hide();
    await until(() => !Main.overview.visible && !Main.overview.animationInProgress, 10000);
    window()?.activate(global.get_current_time());
    await until(() => global.display.focus_window === window(), 5000);
    check('the app is up and focused', global.display.focus_window === window());
    await sleep(1000);

    const {x: mx, y: my, width: W, height: H} = Main.layoutManager.primaryMonitor;
    const bottom = [mx + W / 2, my + H - 2];
    say('LOG', `size class ${Main.layoutManager.size_class}, monitor ${W}x${H}, ` +
        `edge drag ${Main.overview._singleFingerOverviewEdgeDrag?.enabled}, ` +
        `overview gesture ${Main.overview._singleFingerOverviewGesture?.enabled}`);

    // C first, while the app is shown: up a little, then back below where it began
    await swipe(bottom, [mx + W / 2, my + H - 2], 900, [mx + W / 2, my + H * 0.8]);
    await sleep(1500);
    check('C: up and back down leaves the app shown', !Main.overview.visible, `overview visible ${Main.overview.visible}`);

    // A
    await swipe(bottom, [mx + W / 2, my + H * 0.45], 400);
    await until(() => Main.overview.visible && !Main.overview.animationInProgress, 5000);
    check('A: a swipe up from the bottom edge shows the overview', Main.overview.visible,
        `overview visible ${Main.overview.visible}`);

    // B: the window's card, swiped up off the screen
    await sleep(500);
    const find = actor => actor.metaWindow === window() && actor.constructor.name.includes('WindowPreview')
        ? actor : actor.get_children().map(find).find(Boolean);
    const preview = find(Main.layoutManager.overviewGroup);
    let center = [mx + W / 2, my + H / 2];
    if (preview) {
        const [px, py] = preview.get_transformed_position();
        const [pw, ph] = preview.get_transformed_size();
        center = [px + pw / 2, py + ph / 2];
    }
    say('LOG', `the card ${preview ? 'found' : 'not found, the middle of the screen'} at ${center.map(Math.round)}, ` +
        `overview state ${Main.overview._shownState}`);
    // a flick, as a finger closes an app: GNOME Mobile closes the card's workspace above -0.9 px/ms. Not counted: in
    // this headless shell neither the card's pan nor the overview's own takes it, also with no extension at all
    // (2026-12-06), so it says nothing about Atoll yet; the phone's fingers decide
    await swipe(center, [center[0], my + 2], 120);
    await until(() => !window(), 10000);
    say('LOG', `B: the card swiped up closes the app's window: ${window() ? 'no, still open' : 'yes'}`);

    client.quit();
    await until(() => !window(), 10000);

    // D: two apps, one workspace each, and the bottom edge's horizontal swipe between them
    const first = spawnClient('atoll-ws-1');
    await until(() => windowTitled('atoll-ws-1')?.get_compositor_private()?.mapped, 120000);
    const second = spawnClient('atoll-ws-2');
    await until(() => windowTitled('atoll-ws-2')?.get_compositor_private()?.mapped, 120000);
    await until(() => !Main.overview.visible && !Main.overview.animationInProgress, 10000);
    windowTitled('atoll-ws-2').activate(global.get_current_time());
    await until(() => global.display.focus_window === windowTitled('atoll-ws-2'), 5000);
    await sleep(1000);
    const [w1, w2] = [windowTitled('atoll-ws-1'), windowTitled('atoll-ws-2')];
    check('D: dynamic workspaces are on', Meta.prefs_get_dynamic_workspaces());
    check('D: two apps sit on two workspaces', !!w1 && !!w2 && w1.get_workspace() !== w2.get_workspace(),
        `workspaces ${global.workspace_manager.n_workspaces}, windows on ${w1?.get_workspace()?.index()} and ` +
        `${w2?.get_workspace()?.index()}`);
    const y = my + H - 2;
    await swipe([mx + W * 0.2, y], [mx + W * 0.8, y], 300);
    await until(() => global.display.focus_window === w1, 5000);
    check('D: a swipe right along the bottom edge focuses the other app', global.display.focus_window === w1,
        `focus ${global.display.focus_window?.title}`);
    await sleep(500);
    await swipe([mx + W * 0.8, y], [mx + W * 0.2, y], 300);
    await until(() => global.display.focus_window === w2, 5000);
    check('D: and a swipe left brings the first back', global.display.focus_window === w2,
        `focus ${global.display.focus_window?.title}`);
    first.quit();
    second.quit();
    say(failures ? `${failures} FAILED` : 'ALL PASSED');
    Meta.exit(failures ? Meta.ExitCode.ERROR : Meta.ExitCode.SUCCESS);
}
