// bootloader.sh's automation script, inside GNOME Shell started with --mode=atoll, with a stand-in for logind on the
// system bus. shell@atoll's own part has no device tree node here (a container has none), so the script makes the
// part itself, once with a device tree that has mode-bootloader and once with one that has not:
//   A  no mode-bootloader: no item
//   B  with it: the item is in the power menu, and activating it opens the dialog without calling logind
//   C  Cancel: the dialog is gone, logind was not called
//   D  Restart: SetRebootParameter("bootloader"), then Reboot, in this order and nothing else
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GObject from 'gi://GObject';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {ExtensionState} from 'resource:///org/gnome/shell/misc/extensionUtils.js';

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
const calls = () => {
    try {
        return new TextDecoder().decode(GLib.file_get_contents(`${GLib.get_user_runtime_dir()}/login1.log`)[1])
            .split('\n').filter(Boolean);
    } catch {
        return [];
    }
};
function tree(withMode) {
    const root = GLib.dir_make_tmp('bootloader-tree-XXXXXX');
    GLib.mkdir_with_parents(`${root}/soc/pon@800`, 0o755);
    GLib.file_set_contents(`${root}/soc/pon@800/${withMode ? 'mode-bootloader' : 'mode-recovery'}`, 'x');
    return root;
}
function findButton(actor, label) {
    if (actor instanceof St.Button && actor.label === label)
        return actor;
    for (const child of actor.get_children()) {
        const found = findButton(child, label);
        if (found)
            return found;
    }
    return null;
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
    const atoll = Main.extensionManager.lookup('shell@atoll');
    await until(() => atoll?.state === ExtensionState.ACTIVE && atoll.stateObj?._started, 30000);
    check('shell@atoll runs', atoll?.stateObj?._started === true);
    check('the bootloader part is among its parts', atoll?.stateObj?._running?.includes('bootloader'),
        JSON.stringify(atoll?.stateObj?._running));

    const {RestartToBootloader} = await import(`${atoll.dir.get_uri()}/bootloader.js`);
    // the shell's SystemActions asks gnome-session whether a restart is possible, and there is none in the test: a
    // stand-in with the one property the part follows
    const Actions = GObject.registerClass({
        Properties: {'can-restart': GObject.ParamSpec.boolean('can-restart', null, null, GObject.ParamFlags.READWRITE, false)},
    }, class Actions extends GObject.Object {});
    const systemActions = new Actions();
    const gettext = s => s;
    await until(() => Main.panel.statusArea.quickSettings._system?._systemItem, 30000);
    const menu = Main.panel.statusArea.quickSettings._system._systemItem.menu;
    const items = () => menu._getMenuItems().length;
    const before = items();

    const without = new RestartToBootloader({gettext, systemActions, deviceTree: tree(false)});
    check('A: a device tree without mode-bootloader adds no item', without.item === null && items() === before,
        `${items()} items, was ${before}`);
    without.destroy();

    const part = new RestartToBootloader({gettext, systemActions, deviceTree: tree(true)});
    check('B: a device tree with mode-bootloader adds the item', part.item !== null && items() === before + 1);
    check('B: hidden where Restart is not available', part.item?.visible === false);
    systemActions.can_restart = true;
    check('B: shown where Restart is', part.item?.visible === true);
    const labels = menu._getMenuItems().map(i => i.label?.text);
    check('B: next to the other power choices, before the session ones',
        labels.indexOf('Restart to Bootloader…') > labels.indexOf('Restart…') &&
        labels.indexOf('Restart to Bootloader…') < labels.indexOf('Log Out…'), labels.join(' | '));

    part.item.activate(null);
    await until(() => part.dialog, 5000);
    check('B: activating it opens the confirmation dialog', part.dialog !== null);
    await sleep(500);
    check('B: nothing asked of logind before the answer', calls().length === 0, calls().join(','));

    findButton(part.dialog.buttonLayout, 'Cancel').emit('clicked', Clutter.get_current_event());
    await until(() => part.dialog === null, 5000);
    await sleep(500);
    check('C: Cancel closes the dialog and asks logind nothing', part.dialog === null && calls().length === 0,
        calls().join(','));

    part.item.activate(null);
    await until(() => part.dialog, 5000);
    findButton(part.dialog.buttonLayout, 'Restart').emit('clicked', Clutter.get_current_event());
    await until(() => calls().length >= 2, 10000);
    check('D: Restart sets the reboot parameter, then reboots', JSON.stringify(calls()) ===
        JSON.stringify(['SetRebootParameter bootloader', 'Reboot false']), calls().join(','));
    part.destroy();
    check('the item goes with the part', items() === before, `${items()} items`);
    say(failures ? `${failures} FAILED` : 'ALL PASSED');
    Meta.exit(failures ? Meta.ExitCode.ERROR : Meta.ExitCode.SUCCESS);
}
