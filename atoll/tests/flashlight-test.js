// flashlight.sh's test: shell-atoll/flashlight.js on gjs alone, on a fake sysfs.
//   A  finding the LED: the 6T's two colours (the white one lit), "torch" before "flash", level a quarter of the range
//   B  no LED, a LED with max_brightness 0 or unreadable: no toggle
//   C  a tap lights the LED, a second tap turns it off; the toggle follows the file
//   D  the file changed elsewhere: read back when the quick settings open
//   E  a file that cannot be read: unavailable, and a tap does nothing; a refused write: unavailable until the next open
//   F  destroy() turns the LED off if this part lit it, not if it was lit elsewhere
import GLib from 'gi://GLib';

import {Flashlight, findTorch} from '../shell-atoll/flashlight.js';

let failures = 0;
function check(name, ok, detail = '') {
    console.log(`TEST ${ok ? 'PASS' : 'FAIL'} ${name} ${detail}`);
    if (!ok)
        failures++;
}

const root = GLib.dir_make_tmp('atoll-flashlight-XXXXXX');
let count = 0;
function sysfs(leds) {
    const dir = `${root}/${count++}`;
    for (const [name, {max, brightness}] of Object.entries(leds)) {
        GLib.mkdir_with_parents(`${dir}/${name}`, 0o755);
        if (max !== undefined)
            GLib.file_set_contents(`${dir}/${name}/max_brightness`, `${max}\n`);
        if (brightness !== undefined)
            GLib.file_set_contents(`${dir}/${name}/brightness`, `${brightness}\n`);
    }
    GLib.mkdir_with_parents(dir, 0o755);
    return dir;
}
const read = (dir, name) => parseInt(new TextDecoder().decode(GLib.file_get_contents(`${dir}/${name}/brightness`)[1]));
const write = (dir, name, v) => GLib.file_set_contents(`${dir}/${name}/brightness`, `${v}\n`);
const flush = () => new Promise(resolve => GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));

// logind's SetBrightness: writes the LED's file, or refuses
function rig(dir, {refuse = false} = {}) {
    const t = {states: [], writes: [], tap: null, open: null, destroyed: false, refuse};
    t.part = new Flashlight({
        ledsDir: dir,
        makeToggle: onTap => {
            t.tap = onTap;
            return {setState: s => t.states.push(s), destroy: () => (t.destroyed = true)};
        },
        onOpen: callback => {
            t.open = callback;
            return () => (t.open = null);
        },
        setBrightness: async (name, value) => {
            t.writes.push([name, value]);
            if (t.refuse)
                throw new Error('Access denied');
            write(dir, name, value);
        },
    });
    t.last = () => t.states.at(-1);
    return t;
}

// ---- A ----
{
    const dir = sysfs({
        'yellow:flash': {max: 255, brightness: 0},
        'white:flash': {max: 255, brightness: 0},
    });
    const torch = findTorch(dir);
    check('A the white LED of two', torch?.name === 'white:flash', JSON.stringify(torch));
    check('A a quarter of 255', torch?.level === 64, `${torch?.level}`);
    const both = sysfs({'x:flash': {max: 255, brightness: 0}, 'y:torch': {max: 100, brightness: 0}});
    check('A torch before flash', findTorch(both)?.name === 'y:torch' && findTorch(both)?.level === 25);
    const small = sysfs({'led:white:flash': {max: 1, brightness: 0}});
    check('A at least 1', findTorch(small)?.level === 1);
    const other = sysfs({'phone:white:status': {max: 255, brightness: 0}});
    check('A other functions are no torch', findTorch(other) === null);
}

// ---- B ----
{
    let made = 0;
    const make = dir => new Flashlight({ledsDir: dir, makeToggle: () => (made++, {setState() {}, destroy() {}}),
        onOpen: () => () => {}});
    make(`${root}/missing`).destroy();
    make(sysfs({})).destroy();
    make(sysfs({'a:flash': {max: 0, brightness: 0}})).destroy();
    make(sysfs({'a:flash': {brightness: 0}})).destroy();
    check('B no LED, max 0, no max_brightness: no toggle', made === 0, `${made}`);
}

// ---- C ----
{
    const dir = sysfs({'white:flash': {max: 255, brightness: 0}, 'yellow:flash': {max: 255, brightness: 0}});
    const t = rig(dir);
    check('C starts off', t.last() === 'off' && t.part.state === 'off', t.states.join());
    t.tap();
    check('C a tap shows on at once', t.last() === 'on');
    await flush();
    check('C the LED burns at 64', read(dir, 'white:flash') === 64 && t.writes[0].join() === 'white:flash,64',
        JSON.stringify(t.writes));
    check('C the other colour is left alone', read(dir, 'yellow:flash') === 0);
    t.tap();
    await flush();
    check('C a second tap turns it off', read(dir, 'white:flash') === 0 && t.last() === 'off',
        `${read(dir, 'white:flash')} ${t.last()}`);
    t.part.destroy();
    check('C destroy removes the toggle', t.destroyed);
}

// ---- D ----
{
    const dir = sysfs({'white:flash': {max: 255, brightness: 0}});
    const t = rig(dir);
    write(dir, 'white:flash', 255);
    check('D not read before the menu opens', t.last() === 'off');
    t.open();
    check('D lit elsewhere: on after opening', t.last() === 'on', t.last());
    write(dir, 'white:flash', 0);
    t.open();
    check('D turned off elsewhere: off after opening', t.last() === 'off', t.last());
    t.part.destroy();
    check('D destroy disconnects the menu', t.open === null);
}

// ---- E ----
{
    const dir = sysfs({'white:flash': {max: 255}});
    const t = rig(dir);
    check('E no brightness file: unavailable', t.last() === 'unavailable', t.last());
    t.tap();
    await flush();
    check('E a tap does nothing', t.writes.length === 0);
    write(dir, 'white:flash', 0);
    t.open();
    check('E readable again after opening', t.last() === 'off', t.last());
    t.part.destroy();

    const refused = sysfs({'white:flash': {max: 255, brightness: 0}});
    const r = rig(refused, {refuse: true});
    r.tap();
    await flush();
    check('E a refused write: unavailable', r.last() === 'unavailable' && read(refused, 'white:flash') === 0, r.last());
    r.tap();
    await flush();
    check('E and no second try', r.writes.length === 1);
    r.open();
    check('E available again after opening', r.last() === 'off', r.last());
    r.part.destroy();
}

// ---- F ----
{
    const dir = sysfs({'white:flash': {max: 255, brightness: 0}});
    const t = rig(dir);
    t.tap();
    await flush();
    t.part.destroy();
    await flush();
    check('F destroy turns off what it lit', read(dir, 'white:flash') === 0 && t.writes.at(-1).join() === 'white:flash,0',
        JSON.stringify(t.writes));

    const elsewhere = sysfs({'white:flash': {max: 255, brightness: 0}});
    const u = rig(elsewhere);
    write(elsewhere, 'white:flash', 255);
    u.open();
    u.part.destroy();
    await flush();
    check('F and leaves what burns from elsewhere', read(elsewhere, 'white:flash') === 255 && u.writes.length === 0);

    const gone = sysfs({'white:flash': {max: 255, brightness: 0}});
    const v = rig(gone);
    v.tap();
    await flush();
    write(gone, 'white:flash', 0);
    v.open();
    write(gone, 'white:flash', 255);
    v.part.destroy();
    await flush();
    check('F and what was turned off elsewhere and on again is not ours', v.writes.length === 1, JSON.stringify(v.writes));
}

GLib.spawn_command_line_sync(`rm -rf ${root}`);
console.log(failures === 0 ? 'TEST ALL PASSED' : `TEST ${failures} FAILED`);
imports.system.exit(failures === 0 ? 0 : 1);
