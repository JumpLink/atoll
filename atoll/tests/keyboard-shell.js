// keyboard-shell.sh's automation script, inside GNOME Shell started with --mode=atoll: with shell@atoll running (and
// shell@vibeos off), vibeos.Shell is on the session bus with KeyboardOverlap and, with VibeOS's keyboard/motion.js,
// the signal KeyboardMotion (iixus). A window of an app whose desktop file says X-Vibeos-Keyboard=overlay is in front:
//   A  the keyboard opens: KeyboardOverlap becomes what the keys cover of the window, and, with motion.js, a
//      KeyboardMotion ends there (to == KeyboardOverlap, the curve 'ease-out-cubic')
//   B  the keyboard closes: KeyboardOverlap is 0 again, and a KeyboardMotion ends at or below 0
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
        await sleep(50);
    }
    return cond();
}
Gio._promisify(Gio.DBusConnection.prototype, 'call');

const window = () => global.display.list_all_windows().find(w => w.title === 'keyboard-overlay');

function spawnClient() {
    const lines = [];
    const launcher = new Gio.SubprocessLauncher({flags: Gio.SubprocessFlags.STDIN_PIPE | Gio.SubprocessFlags.STDOUT_PIPE});
    launcher.setenv('GDK_DEBUG', 'no-portals', true);
    launcher.setenv('GSK_RENDERER', 'cairo', true);
    launcher.setenv('GTK_A11Y', 'none', true);
    const proc = launcher.spawnv(['gjs', '-m', `${DIR}/keyboard-overlay-client.js`, 'test.atoll.KeyboardOverlay']);
    const out = new Gio.DataInputStream({base_stream: proc.get_stdout_pipe()});
    const read = () => out.read_line_async(GLib.PRIORITY_DEFAULT, null, (stream, res) => {
        const [line] = stream.read_line_finish_utf8(res);
        if (line === null)
            return;
        lines.push(line);
        read();
    });
    read();
    return {proc, lines, send: cmd => proc.get_stdin_pipe().write_all(new TextEncoder().encode(`${cmd}\n`), null)};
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
    const atoll = () => Main.extensionManager.lookup('shell@atoll')?.stateObj;
    await until(() => (atoll()?._parts?.length ?? 0) > 0, 30000);
    check('shell@atoll running, shell@vibeos off', (atoll()?._parts?.length ?? 0) > 0 &&
        Main.extensionManager.lookup('shell@vibeos')?.state !== 1);

    new Gio.Settings({schema_id: 'org.gnome.desktop.a11y.applications'}).set_boolean('screen-keyboard-enabled', true);
    const hasMotion = GLib.file_test(`${GLib.path_get_dirname(GLib.path_get_dirname(DIR))}/shell@vibeos/keyboard/motion.js`,
        GLib.FileTest.EXISTS);
    // (the tests' own copy of the extensions, next to each other: DIR is the test's directory, with the script)
    const vibeosDir = GLib.build_filenamev([GLib.getenv('XDG_DATA_DIRS').split(':')[0], 'gnome-shell', 'extensions',
        'shell@vibeos', 'keyboard', 'motion.js']);
    const motionThere = GLib.file_test(vibeosDir, GLib.FileTest.EXISTS) || hasMotion;

    // the slides' values are GNOME Shell Mobile's keyboard's (Debian's slides on another curve and geometry): there they
    // are checked, here only that one was announced
    const mobile = !!Meta.Window.prototype.is_alien;
    const call = (member, iface = 'vibeos.Shell') => Gio.DBus.session.call('vibeos.Shell', '/vibeos/Shell', iface, member,
        null, null, Gio.DBusCallFlags.NONE, -1, null);
    let xml = '';
    try {
        xml = (await call('Introspect', 'org.freedesktop.DBus.Introspectable')).deepUnpack()[0];
    } catch (e) {
        say('LOG', `no vibeos.Shell: ${e.message}`);
    }
    const iface = xml ? Gio.DBusNodeInfo.new_for_xml(xml).lookup_interface('vibeos.Shell') : null;
    check('vibeos.Shell has the property KeyboardOverlap (u)', iface?.lookup_property('KeyboardOverlap')?.signature === 'u');
    const signal = iface?.lookup_signal('KeyboardMotion');
    check(motionThere ? 'vibeos.Shell has the signal KeyboardMotion (iixus)' : 'no keyboard/motion.js in VibeOS: no KeyboardMotion',
        motionThere ? signal?.args.map(a => a.signature).join('') === 'iixus' : !signal);

    const overlap = async () => (await Gio.DBus.session.call('vibeos.Shell', '/vibeos/Shell',
        'org.freedesktop.DBus.Properties', 'Get', new GLib.Variant('(ss)', ['vibeos.Shell', 'KeyboardOverlap']), null,
        Gio.DBusCallFlags.NONE, -1, null)).recursiveUnpack()[0];
    const motions = [];
    Gio.DBus.session.signal_subscribe('vibeos.Shell', 'vibeos.Shell', 'KeyboardMotion', '/vibeos/Shell', null,
        Gio.DBusSignalFlags.NONE, (_c, _s, _p, _i, _n, params) => motions.push(params.recursiveUnpack()));

    const client = spawnClient();
    await until(() => window()?.get_compositor_private()?.mapped && client.lines.includes('client up'), 120000);
    Main.overview.hide();
    window()?.activate(global.get_current_time());
    await until(() => global.display.focus_window === window(), 5000);
    await sleep(1000);
    check('the overlay app is in front', global.display.focus_window === window());
    check('nothing is covered yet', await overlap() === 0);

    const rect = r => ({x: r.x, y: r.y, width: r.width, height: r.height});
    const frame0 = rect(window().get_frame_rect());

    // A
    client.send('focus-bottom');
    await until(() => client.lines.includes('field bottom has the focus'), 10000);
    await sleep(200);
    Main.keyboard.open(Main.layoutManager.primaryIndex);
    await until(() => Main.keyboard.visible, 5000);
    await sleep(1000);
    const keys = Main.keyboard._keyboard;
    const frame = rect(window().get_frame_rect());
    say('LOG', `window before ${JSON.stringify(frame0)} now ${JSON.stringify(frame)}, keys ${keys.height} high at ` +
        `translation ${keys.translation_y}, monitor ${JSON.stringify(Main.layoutManager.keyboardMonitor)}, ` +
        `maximized ${window().maximized_vertically}, drawn ${Main.layoutManager.keyboardBox.visible}`);
    check('A: the window is left as it was (not fitted above the keys, not moved)',
        frame.x === frame0.x && frame.y === frame0.y && frame.width === frame0.width && frame.height === frame0.height,
        `before ${JSON.stringify(frame0)}, now ${JSON.stringify(frame)}`);
    const monitor = Main.layoutManager.keyboardMonitor;
    const covered = Math.max(0, Math.round(frame.y + frame.height - (monitor.y + monitor.height - keys.height)));
    const got = await overlap();
    check('A: the keys cover the window, and KeyboardOverlap says how much', covered > 0 && got === covered,
        `overlap ${got}, expected ${covered}`);
    if (motionThere && mobile) {
        const m = motions.at(-1);
        check('A: KeyboardMotion ends at KeyboardOverlap, on ease-out-cubic, from the screen\'s bottom',
            !!m && m[1] === covered && m[3] > 0 && m[4] === 'ease-out-cubic' && m[0] <= 0, JSON.stringify(m));
    }

    check(motionThere ? 'A: a KeyboardMotion was announced' : 'A: no KeyboardMotion without motion.js',
        motionThere ? motions.length > 0 : motions.length === 0, `${motions.length}`);

    // B
    motions.length = 0;
    Main.keyboard.close();
    await until(() => !Main.keyboard.visible, 5000);
    await sleep(1000);
    check('B: closed: KeyboardOverlap is 0 again', await overlap() === 0, `${await overlap()}`);
    if (motionThere && mobile) {
        const m = motions.at(-1);
        check('B: KeyboardMotion ends at or below the window\'s bottom, from what was covered',
            !!m && m[1] <= 0 && m[0] === covered && m[4] === 'ease-in-quad', JSON.stringify(m));
    }

    check(motionThere ? 'B: a KeyboardMotion was announced' : 'B: no KeyboardMotion without motion.js',
        motionThere ? motions.length > 0 : motions.length === 0, `${motions.length}`);
    client.proc.force_exit();
    say(failures ? `${failures} FAILED` : 'ALL PASSED');
    Meta.exit(failures ? Meta.ExitCode.ERROR : Meta.ExitCode.SUCCESS);
}
