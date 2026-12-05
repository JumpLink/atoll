// The admin prompts as they are drawn (authprompt.js's views, driven by authflow.js) in a headless GNOME Shell of the
// test's own (auth-prompt.sh runs this as the shell's automation script), polkit's helper a stand-in: no polkitd, no
// PAM, nothing authorized. Touches come from a virtual touchscreen of this shell's; pictures go to shots/.
//
//   A  a PIN: the lock screen's PIN pad over the screen blurred and shaded, "Enter PIN", the action's message under it,
//      Cancel under the keys, all centred across the screen (a phone's column on a phone of any width: the Galaxy S20
//      FE at 250 % is 1296x2880 at density 3; a tablet's on the left half turned sideways); 1 4 7 8 and enter tapped go
//      to the helper as "1478"; a wrong one shakes the keys,
//      "Wrong PIN. Try again."; the fifth wrong in a row (four left by the lock screen) counts the lockout down
//   B  Cancel tapped: dismissed, the prompt gone; Escape: the same
//   C  the pattern: the grid, "Draw pattern", its middle dot where the PIN pad's middle key is across the screen; a
//      pattern drawn goes to the helper as its dots
//   D  Swipe (a package from a file, which polkit still asks for): the password from before Swipe, never "Needs a
//      screen lock": without root's record of its form a password field, "Enter password", "Use the PIN or password
//      you had before Swipe." over polkit's message; a password typed and Enter go to the helper; with root's record a
//      PIN, the PIN pad and "Use the PIN you had before Swipe."
//   E  another account: "Needs an administrator"
//   F  locked with a prompt up: gone while locked, back after
//   G  two fingers on the PIN pad, each landing before the other lifts (owner, 12-05: a fast second finger is never
//      lost): on two keys, then twice on one key, every digit counts, in the order they lift
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Shell from 'gi://Shell';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as Signals from 'resource:///org/gnome/shell/misc/signals.js';

export const METRICS = {};
const DIR = GLib.path_get_dirname(GLib.filename_from_uri(import.meta.url)[0]);
const PREFIX = GLib.getenv('AUTH_SHOTS_PREFIX') ?? 'phone';
const EMULATED = !!GLib.getenv('VIBEOS_TEST_EMULATED');
let failures = 0;
const say = (...a) => print('TEST', ...a);
function check(name, ok, detail = '') {
    say(ok ? 'PASS' : 'FAIL', name, detail);
    if (!ok)
        failures++;
}
const sleep = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms * (EMULATED ? 4 : 1), () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));
async function until(cond, ms) {
    const end = Date.now() + ms * (EMULATED ? 4 : 1);
    while (Date.now() < end) {
        if (cond())
            return true;
        await sleep(50);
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
const centre = actor => {
    const [x, y] = actor.get_transformed_position();
    const [w, h] = actor.get_transformed_size();
    return [x + w / 2, y + h / 2];
};
// finger @slot down on @actor's centre, and up
async function land(slot, actor) {
    touchscreen().notify_touch_down(now(), slot, ...centre(actor));
    await sleep(40);
}
async function lift(slot) {
    touchscreen().notify_touch_up(now(), slot);
    await sleep(40);
}
async function tap(actor) {
    const [x, y] = centre(actor);
    touchscreen().notify_touch_down(now(), 0, x, y);
    await sleep(60);
    touchscreen().notify_touch_up(now(), 0);
    await sleep(150);
}
// a finger through @points, [x, y] in stage coordinates
async function draw(points) {
    touchscreen().notify_touch_down(now(), 0, ...points[0]);
    for (const p of points.slice(1)) {
        await sleep(30);
        touchscreen().notify_touch_motion(now(), 0, ...p);
    }
    await sleep(30);
    touchscreen().notify_touch_up(now(), 0);
    await sleep(200);
}
let keyboard = null;
async function key(keyval) {
    keyboard ??= global.stage.context.get_backend().get_default_seat()
        .create_virtual_device(Clutter.InputDeviceType.KEYBOARD_DEVICE);
    keyboard.notify_keyval(now(), keyval, Clutter.KeyState.PRESSED);
    keyboard.notify_keyval(now(), keyval, Clutter.KeyState.RELEASED);
    await sleep(60);
}
async function escape() {
    await key(Clutter.KEY_Escape);
    await sleep(140);
}
// @text (lowercase letters and digits: their keysyms are their codes) typed on a hardware keyboard
async function type(text) {
    for (const c of text)
        await key(c.charCodeAt(0));
}

async function shot(name) {
    const stream = Gio.File.new_for_path(`${DIR}/shots/${PREFIX}-${name}.png`)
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

function* actors(root) {
    for (const child of root.get_children()) {
        yield child;
        yield* actors(child);
    }
}
const named = (root, name) => [...actors(root)].find(a => a.name === name && a.mapped);
const button = (root, label) => [...actors(root)].find(a => a instanceof St.Button && a.accessible_name === label);
// what the actors under @root say: Clutter.Text's (the dialogs'), AndroidText's (the bouncer's), shown ones only
const texts = root => [...actors(root)].filter(a => a.visible)
    .map(a => (a instanceof Clutter.Text ? a.text : a.shown ?? a._text)).filter(t => typeof t === 'string' && t);
const promptLayer = () => Main.layoutManager.modalDialogGroup.get_children()
    .find(a => a.name === 'vibeosAuthPrompt' && a.visible) ?? null;
const dialogLayer = () => Main.layoutManager.modalDialogGroup.get_children()
    .find(a => a.visible && a.name !== 'vibeosAuthPrompt') ?? null;
// where the bouncer's column is centred across the screen, stage px: the middle of a phone's screen whatever its width,
// a tablet's upright, and the middle of a tablet's left half turned sideways
function columnCentre(units) {
    const m = Main.layoutManager.primaryMonitor;
    return m.x + (units.TABLET && m.width > m.height ? m.width / 4 : m.width / 2);
}
// @actor's centre across, within a pixel of @x
const centredAt = (actor, x) => !!actor && Math.abs(centre(actor)[0] - x) <= 1;

class Keyguard extends Signals.EventEmitter {
    constructor() {
        super();
        this.showing = false;
    }

    set(showing) {
        this.showing = showing;
        this.emit('changed');
    }
}

// PolkitAgent.Session, as the flow uses it
const sessions = [];
class Session extends Signals.EventEmitter {
    constructor(user, cookie) {
        super();
        Object.assign(this, {user, cookie, responses: [], cancelled: false});
        sessions.push(this);
    }

    initiate() {
        // the helper asks at once, as polkit-agent-helper-1 does with pam_unix
        GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
            if (!this.cancelled)
                this.emit('request', 'Password: ', false);
            return GLib.SOURCE_REMOVE;
        });
    }

    response(text) {
        this.responses.push(text);
    }

    cancel() {
        this.cancelled = true;
    }
}

const MESSAGE = 'Authentication is required to install an untrusted software package';

export async function run() {
    await sleep(1000);
    const units = await import(`file://${DIR}/ext/units.js`);
    units.geometry.start();
    const {AuthFlow} = await import(`file://${DIR}/ext/authflow.js`);
    const {OwnerSecret} = await import(`file://${DIR}/ext/secret.js`);
    const {ui} = await import(`file://${DIR}/ext/authprompt.js`);
    Main.overview.hide();
    await until(() => !Main.overview.visible, 10000);

    const group = `${DIR}/group`;
    GLib.file_set_contents(group, 'sudo:x:27:user\nvibeos-swipe:x:990:\n');
    const settings = {type: 'pin', get_string() {
        return this.type;
    }, connect: () => 1, disconnect() {}};
    // root's record of the password's form (/var/lib/vibeos/screen-lock), none at first
    GLib.mkdir_with_parents(`${DIR}/forms`, 0o755);
    const secret = new OwnerSecret({groupFile: group, stateFile: `${DIR}/keyguard.json`, helpers: [], user: 'user',
        settings, formDir: `${DIR}/forms`});
    const keyguard = new Keyguard();
    const completed = [];
    const flow = new AuthFlow({secret, keyguard, ui, session: (u, c) => new Session(u, c),
        complete: d => completed.push(d), user: 'user'});
    const ask = (names = ['user']) => flow.initiate('org.freedesktop.packagekit.package-install-untrusted', MESSAGE,
        'package-x-generic', 'cookie', names);
    // the prompt faded in and drawn (the first blurred frame is slow to come under emulation)
    const settle = async () => {
        await until(() => (promptLayer() ?? dialogLayer())?.opacity === 255, 5000);
        await sleep(900);
    };

    // A
    ask();
    await until(() => promptLayer(), 3000);
    await settle();
    await sleep(2000);
    let layer = promptLayer();
    check('A the prompt is up', !!layer && flow.showing);
    let said = texts(layer ?? new St.Widget());
    check('A "Enter PIN"', said.includes('Enter PIN'), said.join(' | '));
    check('A polkit\'s message under it', said.some(t => MESSAGE.startsWith(t) && t.length > 10) &&
        said.join(' ').includes('untrusted'), said.join(' | '));
    check('A Cancel under the keys', !!button(layer, 'Cancel'));
    const middle = columnCentre(units);
    const prompt = [...actors(layer)].find(a => a.visible && a.shown === 'Enter PIN');
    check('A the keys, "Enter PIN" and Cancel centred across the screen',
        ['2', '5', '8', '0'].every(k => centredAt(named(layer, k), middle)) && centredAt(prompt, middle) &&
        centredAt(button(layer, 'Cancel'), middle),
        `the middle ${middle}: 5 at ${centre(named(layer, '5'))[0]}, "Enter PIN" at ${prompt && centre(prompt)[0]}, ` +
        `Cancel at ${centre(button(layer, 'Cancel'))[0]}`);
    await shot('pin');
    for (const digit of ['1', '4', '7', '8'])
        await tap(named(layer, digit));
    await shot('pin-typed');
    await tap(named(layer, 'enter'));
    await until(() => sessions.at(-1).responses.length > 0, 2000);
    check('A 1 4 7 8 and enter: "1478" to the helper', sessions.at(-1).responses.join() === '1478',
        sessions.at(-1).responses.join());
    sessions.at(-1).emit('completed', false);
    await sleep(300);
    said = texts(layer);
    check('A wrong: "Wrong PIN. Try again."', said.includes('Wrong PIN. Try again.'), said.join(' | '));
    await sleep(600);
    await shot('pin-wrong');
    // three more wrong ones make five in a row
    for (let i = 0; i < 3; i++) {
        await until(() => sessions.at(-1).responses.length === 0, 500);
        for (const digit of ['0', '0', '0', '0'])
            await tap(named(layer, digit));
        await tap(named(layer, 'enter'));
        await until(() => sessions.at(-1).responses.length > 0, 2000);
        sessions.at(-1).emit('completed', false);
        await sleep(300);
    }
    check('A four wrong: counted with the lock screen\'s', secret.failures === 4, `${secret.failures}`);
    for (const digit of ['0', '0', '0', '0'])
        await tap(named(layer, digit));
    await tap(named(layer, 'enter'));
    await until(() => sessions.at(-1).responses.length > 0, 2000);
    sessions.at(-1).emit('completed', false);
    await sleep(800);
    said = texts(layer);
    check('A the fifth: a lockout counted down', secret.lockedOut && said.some(t => /^Try again in \d+ seconds?\.$/.test(t)),
        said.join(' | '));
    await shot('pin-lockout');
    // the lockout over, as if 30 s had gone
    secret.lockedUntil = Date.now() - 1;
    await secret.succeeded('1478', 'pin');

    // B
    await sleep(1200);
    await tap(button(layer, 'Cancel'));
    await until(() => !promptLayer(), 2000);
    check('B Cancel: dismissed, the prompt gone', completed.at(-1) === true && !promptLayer() && !flow.showing,
        completed.join());
    ask();
    await until(() => promptLayer(), 3000);
    await settle();
    await escape();
    await until(() => !promptLayer(), 2000);
    check('B Escape: dismissed', completed.at(-1) === true && completed.length === 2 && !promptLayer());

    // C
    settings.type = 'pattern';
    ask();
    await until(() => promptLayer(), 3000);
    await settle();
    layer = promptLayer();
    said = texts(layer ?? new St.Widget());
    check('C the pattern: "Draw pattern"', said.includes('Draw pattern'), said.join(' | '));
    const dot = [...actors(layer)].find(a => a.kind === 'pattern')?._cells[4].cell;
    check('C its middle dot centred across the screen', centredAt(dot, columnCentre(units)),
        `the middle ${columnCentre(units)}, the dot at ${dot && centre(dot)[0]}`);
    await shot('pattern');
    // 1 4 7 8: down the left column, then right along the bottom (reference px of the phone's grid)
    const [x0, y0] = layer.get_transformed_position();
    const grid = (cx, cy) => [x0 + units.px(cx), y0 + units.px(cy)];
    const o = (await import(`file://${DIR}/ext/bouncer.js`)).bouncerOffsets();
    const dy = units.TABLET ? (852 + 1716) / 2 + o.keys - 1320 : 0, dx = o.dx;
    const path = [];
    for (const [ax, ay, bx, by] of [[192, 972, 192, 1668], [192, 1668, 540, 1668]]) {
        for (let t = 0; t <= 1.0001; t += 0.1)
            path.push(grid(ax + (bx - ax) * t + dx, ay + (by - ay) * t + dy));
    }
    await draw(path);
    await until(() => sessions.at(-1).responses.length > 0, 2000);
    check('C a pattern drawn: its dots to the helper', sessions.at(-1).responses.join() === '1478',
        sessions.at(-1).responses.join());
    sessions.at(-1).emit('completed', true);
    await until(() => !promptLayer(), 3000);
    check('C authorized: the prompt goes, not dismissed', completed.at(-1) === false && !promptLayer());
    settings.type = 'pin';

    // D
    GLib.file_set_contents(group, 'sudo:x:27:user\nvibeos-swipe:x:990:user\n');
    secret.refresh();
    const before = sessions.length;
    ask();
    await until(() => promptLayer() || dialogLayer(), 3000);
    await settle();
    layer = promptLayer();
    said = texts(layer ?? new St.Widget());
    check('D Swipe, no record of the form: a prompt and a session, no "Needs a screen lock"', !!layer &&
        !dialogLayer() && sessions.length === before + 1 && !said.includes('Needs a screen lock'), said.join(' | '));
    check('D "Enter password", "before Swipe" over polkit\'s message', said.includes('Enter password') &&
        said.join(' ').includes('Use the PIN or password you had before Swipe.'), said.join(' | '));
    await shot('swipe-password');
    await type('hunter2');
    await key(Clutter.KEY_Return);
    await until(() => sessions.at(-1).responses.length > 0, 2000);
    check('D typed and Enter: the password to the helper', sessions.at(-1).responses.join() === 'hunter2',
        `${sessions.at(-1).responses.length} response(s)`);
    sessions.at(-1).emit('completed', true);
    await until(() => !promptLayer(), 3000);
    check('D authorized: the prompt goes, not dismissed', completed.at(-1) === false && !promptLayer());

    GLib.file_set_contents(`${DIR}/forms/user`, 'pin\n');
    ask();
    await until(() => promptLayer(), 3000);
    await settle();
    layer = promptLayer();
    said = texts(layer ?? new St.Widget());
    check('D Swipe, root says PIN: the PIN pad, "Use the PIN you had before Swipe."', said.includes('Enter PIN') &&
        !!named(layer, '5') && said.join(' ').includes('Use the PIN you had before Swipe.'), said.join(' | '));
    await shot('swipe-pin');
    await tap(button(layer, 'Cancel'));
    await until(() => !flow.current, 2000);
    check('D Cancel: dismissed', completed.at(-1) === true && !flow.current);
    GLib.unlink(`${DIR}/forms/user`);
    GLib.file_set_contents(group, 'sudo:x:27:user\nvibeos-swipe:x:990:\n');
    secret.refresh();
    await sleep(400);

    // E
    flow.initiate('org.example.other', 'Authentication is required to change another user\'s settings', '',
        'cookie', ['root']);
    await until(() => dialogLayer(), 3000);
    await settle();
    layer = dialogLayer();
    said = texts(layer ?? new St.Widget());
    check('E another account: "Needs an administrator"', said.includes('Needs an administrator'), said.join(' | '));
    await shot('admin');
    await tap(button(layer, 'OK'));
    await until(() => !flow.current, 2000);
    check('E OK: dismissed', completed.at(-1) === true);
    await sleep(400);

    // F
    ask();
    await until(() => promptLayer(), 3000);
    keyguard.set(true);
    await sleep(300);
    check('F locked: the prompt away, the request kept', !promptLayer() && !!flow.current);
    keyguard.set(false);
    await until(() => promptLayer(), 2000);
    check('F unlocked: back', !!promptLayer() && flow.showing);
    flow.back();
    await until(() => !promptLayer(), 2000);
    check('F back: dismissed', completed.at(-1) === true);

    // G
    ask();
    await until(() => promptLayer(), 3000);
    await settle();
    layer = promptLayer();
    await until(() => sessions.at(-1).responses.length === 0, 500);
    await land(0, named(layer, '1'));
    await land(1, named(layer, '4'));
    await lift(0);
    await lift(1);
    await land(0, named(layer, '7'));
    await land(1, named(layer, '7'));
    await lift(0);
    await lift(1);
    await tap(named(layer, '8'));
    await tap(named(layer, 'enter'));
    await until(() => sessions.at(-1).responses.length > 0, 2000);
    check('G two fingers overlapping, on two keys and on one: every digit',
        sessions.at(-1).responses.join() === '14778',
        `${sessions.at(-1).responses.join().length} digits`);
    sessions.at(-1).emit('completed', true);
    await until(() => !promptLayer(), 3000);

    flow.destroy();
    secret.destroy();
    say(failures ? `${failures} FAILED` : 'ALL PASSED');
}
