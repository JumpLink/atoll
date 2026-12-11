// quicksettings-pull.sh's automation script, inside GNOME Shell Mobile started with --mode=atoll: the quick settings
// pulled down by touch from the top bar, with a virtual touchscreen of this shell's own.
//
//   A  a swipe down from the top bar opens the quick settings, with no app and with an app's window under it
//   B  a swipe back up closes them
//   C  a tap on the top bar leaves them closed, and the app's window where it was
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
async function swipe(from, to, ms) {
    touchscreen().notify_touch_down(now(), 0, ...from);
    const steps = Math.max(2, Math.round(ms / 16));
    for (let i = 1; i <= steps; i++) {
        await sleep(16);
        touchscreen().notify_touch_motion(now(), 0, from[0] + (to[0] - from[0]) * i / steps,
            from[1] + (to[1] - from[1]) * i / steps);
    }
    await sleep(16);
    touchscreen().notify_touch_up(now(), 0);
}

const menu = () => Main.panel.statusArea.quickSettings?.menu;
const windowTitled = title => global.display.list_all_windows().find(w => w.title === title);

function spawnClient(title) {
    const launcher = new Gio.SubprocessLauncher({
        flags: Gio.SubprocessFlags.STDIN_PIPE | Gio.SubprocessFlags.STDOUT_SILENCE,
    });
    launcher.setenv('GDK_DEBUG', 'no-portals', true);
    launcher.setenv('GSK_RENDERER', 'cairo', true);
    launcher.setenv('GTK_A11Y', 'none', true);
    const proc = launcher.spawnv(['gjs', '-m', `${DIR}/gestures-client.js`, title]);
    return () => proc.get_stdin_pipe().write_all(new TextEncoder().encode('quit\n'), null);
}

// down from the top bar: the menu open and still
async function pullDown() {
    const {x, y, width, height} = Main.layoutManager.primaryMonitor;
    await swipe([x + width / 2, y + 5], [x + width / 2, y + height * 0.5], 300);
    await until(() => menu().isOpen, 3000);
    await sleep(500);
}

// one round of A, B and C, called WHAT
async function round(what) {
    const {x, y, width, height} = Main.layoutManager.primaryMonitor;
    const top = windowTitled('atoll-pull')?.get_frame_rect().y;
    await pullDown();
    check(`A, ${what}: a swipe down from the top bar opens the quick settings`, menu().isOpen,
        `isOpen ${menu().isOpen}`);
    await swipe([x + width / 2, y + height * 0.5], [x + width / 2, y + 20], 300);
    await until(() => !menu().isOpen, 3000);
    await sleep(500);
    check(`B, ${what}: a swipe back up closes them`, !menu().isOpen, `isOpen ${menu().isOpen}`);
    await swipe([x + width / 2, y + 5], [x + width / 2, y + 5], 100);
    await sleep(800);
    check(`C, ${what}: a tap on the top bar leaves them closed`, !menu().isOpen, `isOpen ${menu().isOpen}`);
    if (top !== undefined)
        check(`C, ${what}: and the window where it was`, windowTitled('atoll-pull')?.get_frame_rect().y === top,
            `y ${top} -> ${windowTitled('atoll-pull')?.get_frame_rect().y}`);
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
    const running = () => Main.extensionManager.lookup('shell@atoll')?.stateObj?._started === true;
    await until(running, 30000);
    check('unlocked, shell@atoll running', !Main.screenShield.locked && running());
    if (!Main.panel._panGesture) {
        say('SKIP', 'no pull-down gesture on the top bar: not GNOME Shell Mobile');
        Meta.exit(Meta.ExitCode.SUCCESS);
        return;
    }
    Main.overview.hide();
    await until(() => !Main.overview.visible && !Main.overview.animationInProgress, 10000);
    await sleep(1000);

    await round('no app');

    const quit = spawnClient('atoll-pull');
    await until(() => windowTitled('atoll-pull')?.get_compositor_private()?.mapped, 120000);
    windowTitled('atoll-pull').activate(global.get_current_time());
    await until(() => global.display.focus_window === windowTitled('atoll-pull'), 5000);
    await sleep(1000);
    await round('over an app');
    quit();

    say(failures ? `${failures} FAILED` : 'ALL PASSED');
    Meta.exit(failures ? Meta.ExitCode.ERROR : Meta.ExitCode.SUCCESS);
}
