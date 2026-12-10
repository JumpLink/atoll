// app-grid.sh's automation script, inside GNOME Shell Mobile started with --mode=atoll: in the phone layout (no dash)
// the app grid holds every favourite app that is installed.
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as Layout from 'resource:///org/gnome/shell/ui/layout.js';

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

    check('the phone layout (size class XSMALL), no dash',
        Main.layoutManager.size_class === Layout.SizeClass.XSMALL && !Main.overview.dash.visible,
        `size class ${Main.layoutManager.size_class}, dash ${Main.overview.dash.visible}`);
    const appSystem = Shell.AppSystem.get_default();
    const favorites = global.settings.get_strv('favorite-apps').filter(id => appSystem.lookup_app(id));
    check('favourites are installed (the test would prove nothing without them)', favorites.length > 0,
        favorites.join(' '));
    const appDisplay = Main.overview._overview.controls._appDisplay;
    const inGrid = () => [...appDisplay._orderedItems].map(i => i.id);
    await until(() => favorites.every(id => inGrid().includes(id)), 5000);
    const missing = favorites.filter(id => !inGrid().includes(id));
    check('the app grid holds every favourite', missing.length === 0, `missing: ${missing.join(' ')}`);

    say(failures ? `${failures} FAILED` : 'ALL PASSED');
    Meta.exit(failures ? Meta.ExitCode.ERROR : Meta.ExitCode.SUCCESS);
}
