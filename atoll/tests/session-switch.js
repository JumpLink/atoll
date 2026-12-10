// session-switch.sh's automation script, inside GNOME Shell started with --mode=atoll. shell@atoll's own part runs with
// the real /usr/share/wayland-sessions; the script makes the part itself, with a sessions directory of its own and a
// spawn that records the command instead of running pkexec:
//   A  fewer than two allowed sessions, or no helper: no item shown
//   B  the item is in the power menu after "Log Out…"
//   C  the dialog lists the allowed sessions only (atoll, vibeos, gnome) with their Name, the current one marked
//   D  Cancel, and Switch with the current one chosen, run nothing
//   E  Switch runs pkexec HELPER ID for the chosen session; a failing pkexec changes nothing and throws nothing
import Clutter from 'gi://Clutter';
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
function sessions(ids) {
    const dir = GLib.dir_make_tmp('sessions-XXXXXX');
    for (const id of ids) {
        GLib.file_set_contents(`${dir}/${id}.desktop`,
            `[Desktop Entry]\nName=${id.toUpperCase()}\nName[de]=${id.toUpperCase()} auf Deutsch\nExec=/bin/true\nType=Application\n`);
    }
    return dir;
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
const click = button => button.emit('clicked', Clutter.get_current_event());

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
    check('the sessionswitch part is among its parts', atoll?.stateObj?._running?.includes('sessionswitch'),
        JSON.stringify(atoll?.stateObj?._running));

    const {SessionSwitch} = await import(`${atoll.dir.get_uri()}/sessionswitch.js`);
    const gettext = s => s;
    await until(() => Main.panel.statusArea.quickSettings._system?._systemItem, 30000);
    const menu = Main.panel.statusArea.quickSettings._system._systemItem.menu;
    const items = () => menu._getMenuItems().length;
    const helper = `${GLib.dir_make_tmp('helper-XXXXXX')}/atoll-try-session`;
    GLib.file_set_contents(helper, '#!/bin/sh\n');
    const calls = [];
    let result = {status: 0, stderr: ''};
    const spawn = async argv => {
        calls.push(argv.join(' '));
        return result;
    };
    const make = (ids, extra = {}) => new SessionSwitch({gettext, sessionsDir: sessions(ids), helper, spawn,
        current: () => 'atoll', ...extra});
    // the extension's own part has the real helper path, which a test machine has not: its item is hidden here
    const before = items();

    const one = make(['atoll', 'gnome-classic', 'evil']);
    check('A: one allowed session: item hidden', one.item?.visible === false);
    one.destroy();
    const nohelper = make(['atoll', 'vibeos', 'gnome'], {helper: '/nonexistent/atoll-try-session'});
    check('A: no helper installed: item hidden', nohelper.item?.visible === false);
    nohelper.destroy();

    const part = make(['atoll', 'vibeos', 'gnome', 'gnome-classic', 'evil']);
    check('B: the item is added to the power menu', part.item !== null && items() === before + 1);
    check('B: shown with three sessions', part.item?.visible === true);
    const labels = menu._getMenuItems().map(i => i.label?.text);
    check('B: after Log Out…', labels.indexOf('Switch Session…') > labels.indexOf('Log Out…') &&
        labels.indexOf('Log Out…') >= 0, labels.join(' | '));

    part.item.activate(null);
    await until(() => part.dialog, 5000);
    check('C: activating it opens the dialog', part.dialog !== null);
    const ids = part.rows.map(r => r.id);
    check('C: lists atoll, vibeos, gnome only', JSON.stringify(ids) === JSON.stringify(['atoll', 'vibeos', 'gnome']),
        ids.join(','));
    check('C: the Name from the .desktop file', part.rows.map(r => r.name).join(',') === 'ATOLL,VIBEOS,GNOME',
        part.rows.map(r => r.name).join(','));
    check('C: atoll is marked as current, the others not',
        JSON.stringify(part.rows.map(r => r.current)) === JSON.stringify([true, false, false]));
    const textOf = actor => (actor instanceof St.Label ? [actor.text] : []).concat(
        actor.get_children().flatMap(textOf));
    check('C: the mark is on screen', textOf(part.rows[0].button).includes('Current session') &&
        !textOf(part.rows[1].button).includes('Current session'), textOf(part.rows[0].button).join('|'));
    check('C: the first other session is chosen and Switch is on', part.rows[1].button.checked &&
        findButton(part.dialog.buttonLayout, 'Switch').reactive);

    click(part.rows[0].button);
    check('D: the current session chosen: Switch is off', findButton(part.dialog.buttonLayout, 'Switch').reactive === false);
    click(findButton(part.dialog.buttonLayout, 'Switch'));
    await sleep(300);
    check('D: Switch with the current one runs nothing', calls.length === 0, calls.join(';'));
    click(findButton(part.dialog.buttonLayout, 'Cancel'));
    await until(() => part.dialog === null, 5000);
    await sleep(300);
    check('D: Cancel closes the dialog and runs nothing', part.dialog === null && calls.length === 0, calls.join(';'));

    part.item.activate(null);
    await until(() => part.dialog, 5000);
    click(findButton(part.dialog.buttonLayout, 'Switch'));
    await until(() => calls.length >= 1, 5000);
    check('E: Switch runs pkexec HELPER vibeos', calls.join(';') === `pkexec ${helper} vibeos`, calls.join(';'));
    check('E: the dialog is closed', await until(() => part.dialog === null, 5000));

    part.item.activate(null);
    await until(() => part.dialog, 5000);
    click(part.rows[2].button);
    result = {status: 126, stderr: 'Error executing command as another user: Not authorized'};
    click(findButton(part.dialog.buttonLayout, 'Switch'));
    await until(() => calls.length >= 2, 5000);
    await sleep(300);
    check('E: the chosen session is gnome, and a dismissed pkexec leaves the shell as it was',
        calls[1] === `pkexec ${helper} gnome` && part.dialog === null && part.item.visible === true, calls.join(';'));

    part.destroy();
    check('the item goes with the part', items() === before, `${items()} items`);
    say(failures ? `${failures} FAILED` : 'ALL PASSED');
    Meta.exit(failures ? Meta.ExitCode.ERROR : Meta.ExitCode.SUCCESS);
}
