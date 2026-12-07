// A launch from the launcher after a language change, with the apps running (launch-language.sh runs this as a
// headless GNOME Shell's automation script). The shell starts in German; two apps of the test's
// (launch-language-app.js) are started, each with a translated name in its desktop file: vibeos.RigFiles ("Dateien",
// D-Bus activatable, as Files is) and vibeos.RigNotes ("Notizen", started by its Exec line). Then Settings' change to
// English, as Settings makes it (launch-language-settings.js), followed by the shell (language.js, as the extension
// has it).
//
//   L  the shell follows: its own language is English, and the apps' entries are read again in it (Shell.AppSystem's
//      installed-changed). What the shell's app system then has for each running app is said (NOTE lines): its
//      lookup gives a new Shell.App for the app's id, with no window, while the window stays with the Shell.App it was
//      tracked to (app_is_stale: an entry whose Name reads differently is dropped from the lookup, running or not)
//   F  Files from its home icon, as the launcher asks (service.js's Launch: the app looked up by its id, then
//      launch.js's launch): its window comes to the front, no splash waits for a window, no second window
//   N  the same for Notes
//   C  the cold path reaching a running app (its activation brings the window it has to the front, and maps none):
//      the splash takes that window, and goes long before its timeout
//   A  a window of the app just launched asking for attention: to the front, whichever Shell.App it was tracked to
import GLib from 'gi://GLib';
import Gio from 'gi://Gio';
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

const DIR = GLib.path_get_dirname(GLib.filename_from_uri(import.meta.url)[0]);
const EMULATED = !!GLib.getenv('VIBEOS_TEST_EMULATED');
const FILES = 'vibeos.RigFiles.desktop', NOTES = 'vibeos.RigNotes.desktop';
let failures = 0;
const say = (...a) => print('TEST', ...a);
function check(name, ok, detail = '') {
    say(ok ? 'PASS' : 'FAIL', name, ok ? '' : detail);
    if (!ok)
        failures++;
}
const note = (...a) => print('TEST NOTE', ...a);
const sleep = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms * (EMULATED ? 4 : 1), () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));
async function until(cond, ms = 5000) {
    const end = Date.now() + ms * (EMULATED ? 4 : 1);
    while (Date.now() < end) {
        if (cond())
            return true;
        await sleep(50);
    }
    return cond();
}

const apps = Shell.AppSystem.get_default();
const tracker = Shell.WindowTracker.get_default();
const normal = () => global.get_window_actors().map(a => a.meta_window)
    .filter(w => w.get_window_type() === Meta.WindowType.NORMAL);
// the app's windows by the id of the Shell.App each was tracked to
const windowsOf = id => normal().filter(w => tracker.get_window_app(w)?.get_id() === id);
const focusId = () => {
    const w = global.display.focus_window;
    return w ? tracker.get_window_app(w)?.get_id() ?? w.get_wm_class() : 'none';
};
function home() {
    for (const w of normal())
        w.minimize();
}
// a home icon's box in device pixels, as the launcher sends it
function iconBox() {
    const area = Main.layoutManager.getWorkAreaForMonitor(Main.layoutManager.primaryIndex);
    const scale = global.display.get_monitor_scale(Main.layoutManager.primaryIndex);
    return [(area.x + area.width / 4) * scale, (area.y + area.height / 2) * scale, 150 * scale, 150 * scale];
}
// what the shell's app system has for a running app: the Shell.App lookup_app gives, and the one its window has
function describe(id) {
    const looked = apps.lookup_app(id);
    const win = windowsOf(id)[0] ?? normal().find(w => w.get_wm_class() === id.replace(/\.desktop$/, ''));
    const owner = win ? tracker.get_window_app(win) : null;
    const running = apps.get_running().filter(a => a.get_id() === id);
    return `lookup_app: "${looked?.get_name()}", ${looked?.get_windows().length} windows; its window's app: ` +
        `"${owner?.get_name()}" (${owner === looked ? 'the same object' : 'another object'}), ` +
        `${owner?.get_windows().length} windows; running with that id: ${running.length}`;
}

export const METRICS = {};


export async function run() {
    await sleep(1000);
    Main.overview.hide();
    await until(() => !Main.overview.visible, 10000);
    const {LaunchTransition} = await import(`file://${DIR}/ext/launch.js`);
    const {LanguageFollow} = await import(`file://${DIR}/ext/language.js`);
    // the shell follows the change as the extension makes it follow (no polkit agent here)
    const follow = new LanguageFollow({_allComponents: {}, _enabledComponents: []}, Main.sessionMode);
    const launch = new LaunchTransition(null);
    const splashUp = () => !!launch._running?.app;

    // the apps, started in German: Files through its bus name (a launch from the launcher), Notes by its Exec line
    check('the shell reads the apps\' names in German',
        apps.lookup_app(FILES)?.get_name() === 'Dateien' && apps.lookup_app(NOTES)?.get_name() === 'Notizen',
        `${apps.lookup_app(FILES)?.get_name()} ${apps.lookup_app(NOTES)?.get_name()}`);
    apps.lookup_app(FILES).activate();
    apps.lookup_app(NOTES).activate();
    const up = await until(() => windowsOf(FILES).length === 1 && windowsOf(NOTES).length === 1, 20000);
    check('both apps\' windows, known by their apps', up, `${windowsOf(FILES).length} ${windowsOf(NOTES).length}`);
    if (!up) {
        finish(launch, follow);
        return;
    }
    const filesWin = windowsOf(FILES)[0], notesWin = windowsOf(NOTES)[0];
    note(`Files before the change: ${describe(FILES)}`);

    // L
    let reloaded = 0;
    apps.connectObject('installed-changed', () => reloaded++, follow);
    const settings = Gio.Subprocess.new(['gjs', '-m', `${DIR}/launch-language-settings.js`, 'en_US.UTF-8'],
        Gio.SubprocessFlags.NONE);
    await new Promise(resolve => settings.wait_async(null, () => resolve()));
    check('L the shell follows Settings: its language is English', await until(() =>
        GLib.getenv('LANG') === 'en_US.UTF-8'), `${GLib.getenv('LANG')}`);
    check('L the apps\' entries are read again in English (installed-changed)',
        await until(() => reloaded > 0, 20000) && apps.lookup_app(FILES)?.get_name() === 'Files',
        `${reloaded} reloads, "${apps.lookup_app(FILES)?.get_name()}"`);
    note(`Files after the change: ${describe(FILES)}`);
    note(`Notes after the change: ${describe(NOTES)}`);

    // F, N
    for (const [what, id, win] of [['F Files', FILES, filesWin], ['N Notes', NOTES, notesWin]]) {
        home();
        await until(() => !global.display.focus_window || focusId() !== id, 3000);
        const windows = normal().length;
        launch.launch(apps.lookup_app(id), iconBox(), '');
        check(`${what} from its home icon: its window to the front`,
            await until(() => global.display.focus_window === win, 3000), `focus ${focusId()}; ${describe(id)}`);
        check(`${what} ... and no splash waits for a window`, await until(() => !splashUp(), 3000),
            `splash up; ${describe(id)}`);
        check(`${what} ... no second window`, normal().length === windows, `${normal().length} vs ${windows}`);
    }

    // C
    home();
    await until(() => focusId() !== FILES, 3000);
    const started = GLib.get_monotonic_time();
    launch._cold(apps.lookup_app(FILES), {x: 100, y: 600, w: 50, h: 50}, '');
    check('C the cold path reaching the running Files: the splash is up', splashUp());
    const gone = await until(() => !launch._running, 8000);
    const ms = Math.round((GLib.get_monotonic_time() - started) / 1000);
    check('C ... and goes with the window Files has, long before its timeout', gone, `still up after ${ms} ms`);
    check('C ... that window in front', await until(() => global.display.focus_window === filesWin, 2000),
        `focus ${focusId()}`);
    if (gone)
        note(`the splash went after ${ms} ms`);

    // A (after INTENT_MS, attention.js's: a window asking within it of the last tap or key comes up anyway)
    home();
    await until(() => focusId() !== NOTES, 3000);
    await sleep(3500);
    launch.expect(apps.lookup_app(NOTES));
    notesWin.set_demands_attention();
    check('A a window of the app just launched asking for attention: to the front',
        await until(() => global.display.focus_window === notesWin, 3000), `focus ${focusId()}; ${describe(NOTES)}`);

    finish(launch, follow);
}

function finish(launch, follow) {
    apps.disconnectObject(follow);
    launch.destroy();
    follow.destroy();
    say(failures ? `${failures} FAILED` : 'ALL PASSED');
}
