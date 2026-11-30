// The AOD's panel and whether the AOD shows (aod-showing.sh runs it on copies whose GNOME Shell imports are stand-ins).
//
//   panels    the panel a device's udev rule leaves the shell: lpm and self_clock writable (the panel's own clock),
//             lpm alone (the S10e from 0.1.6+1: the shell's time), neither (the S20)
//   time      the shell's time goes into the panel's low power mode once the AOD has faded in, once; a panel without
//             one is left alone; with the panel's clock the start waits for its frame, as before
//   showing   power.js's state as vibeos.Shell AodShowing on the test's bus: false awake and black, true with the
//             AOD, each change announced once, and nothing after the service is gone
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import System from 'system';

import {Aod, Panel} from './a/aod.js';
import {Power, State} from './p/power.js';
import {Service} from './p/service.js';

Gio._promisify(Gio.DBusConnection.prototype, 'call');

let failed = 0;
function check(name, ok, detail = '') {
    print(ok ? 'PASS' : 'FAIL', name, detail);
    if (!ok)
        failed++;
}

const wait = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));

// --- the panels

const devices = `${GLib.getenv('AOD_TEST_SYS')}/bus/mipi-dsi/devices`;

function rmTree(path) {
    const file = Gio.File.new_for_path(path);
    const info = file.query_info('standard::type', Gio.FileQueryInfoFlags.NOFOLLOW_SYMLINKS, null);
    if (info.get_file_type() === Gio.FileType.DIRECTORY) {
        const en = file.enumerate_children('standard::name', Gio.FileQueryInfoFlags.NOFOLLOW_SYMLINKS, null);
        for (let i; (i = en.next_file(null));)
            rmTree(`${path}/${i.get_name()}`);
    }
    file.delete(null);
}

function setMode(path, mode) {
    Gio.File.new_for_path(path).set_attribute_uint32('unix::mode', mode, Gio.FileQueryInfoFlags.NONE, null);
}

// one DSI device with these attribute files ({name: mode}, empty), the only one under the test's /sys
let serial = 0;
function device(attrs) {
    rmTree(devices);
    const dir = `${devices}/4-000${serial++}`;
    GLib.mkdir_with_parents(dir, 0o755);
    for (const [name, mode] of Object.entries(attrs)) {
        GLib.file_set_contents(`${dir}/${name}`, '');
        setMode(`${dir}/${name}`, mode);
    }
    return dir;
}

const read = path => new TextDecoder().decode(GLib.file_get_contents(path)[1]);

function canWrite(path) {
    return Gio.File.new_for_path(path).query_info('access::can-write', Gio.FileQueryInfoFlags.NONE, null)
        .get_attribute_boolean('access::can-write');
}

// an Aod as far as shown() looks at it
function fakeAod(panel, useClock) {
    return {_panel: panel, _useClock: useClock, _running: false, _startId: 0,
        _clearStart: Aod.prototype._clearStart, _startClock() {}};
}

async function panels() {
    // the S10e of 0.1.6: both attributes the video group's
    let dir = device({lpm: 0o664, self_clock: 0o664});
    let panel = new Panel();
    check('lpm and self_clock writable: the panel\'s own clock', panel.hasLowPower && panel.hasClock);

    // the S10e from 0.1.6+1: self_clock root's (0644 on the phone; here 0444, which the test's user cannot write)
    dir = device({lpm: 0o664, self_clock: 0o444});
    if (canWrite(`${dir}/self_clock`)) {
        print('SKIP a read-only self_clock: this user writes it anyway (root?)');
    } else {
        panel = new Panel();
        check('lpm alone writable: the shell\'s time, with a low power mode', panel.hasLowPower && !panel.hasClock);

        const aod = fakeAod(panel, false);
        Aod.prototype.shown.call(aod);
        await panel._queue;
        check('the time faded in: the panel into its low power mode', read(`${dir}/lpm`) === '10', read(`${dir}/lpm`));
        check('the time faded in: no clock start waits', aod._startId === 0);
        GLib.file_set_contents(`${dir}/lpm`, '');
        Aod.prototype.shown.call(aod);
        await panel._queue;
        check('shown again: written once only', read(`${dir}/lpm`) === '', read(`${dir}/lpm`));
        panel.lowPower(false);
        await panel._queue;
        check('the wake: out of the low power mode', read(`${dir}/lpm`) === '0', read(`${dir}/lpm`));
        check('self_clock never written', read(`${dir}/self_clock`) === '');
    }

    // the S20: no low power mode at all
    device({});
    panel = new Panel();
    check('no lpm: neither', !panel.hasLowPower && !panel.hasClock);
    let threw = null;
    try {
        Aod.prototype.shown.call(fakeAod(panel, false));
        await panel._queue;
    } catch (e) {
        threw = e;
    }
    check('no lpm: the time faded in, nothing written, nothing thrown', threw === null, `${threw}`);

    // the panel's own clock: its start waits for the frame with the dial, and lpm comes with that start, as before
    dir = device({lpm: 0o664, self_clock: 0o664});
    panel = new Panel();
    const aod = fakeAod(panel, true);
    Aod.prototype.shown.call(aod);
    await panel._queue;
    check('the panel\'s clock: its start waits for the dial\'s frame', aod._startId !== 0);
    check('the panel\'s clock: lpm not written by shown()', read(`${dir}/lpm`) === '', read(`${dir}/lpm`));
    aod._clearStart();
}

// --- vibeos.Shell AodShowing

async function showing() {
    const power = Object.create(Power.prototype);
    for (const [state, want] of [[State.AWAKE, false], [State.ASLEEP, false], [State.DOZING, true]]) {
        power._state = state;
        check(`power.js ${state}: aodShowing ${want}`, power.aodShowing === want);
    }

    // the service as the shell makes it, on the test's bus; the sleep daemon's side is another connection. It
    // watches the window in front (KeyboardOverlap): a display with none, whose signals go nowhere
    globalThis.global ??= {display: {focus_window: null, connectObject() {}, disconnectObject() {}}};
    const service = new Service(null);
    const client = Gio.DBusConnection.new_for_address_sync(GLib.getenv('DBUS_SESSION_BUS_ADDRESS'),
        Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION, null, null);
    const announced = [];
    client.signal_subscribe('vibeos.Shell', 'org.freedesktop.DBus.Properties', 'PropertiesChanged', '/vibeos/Shell',
        null, Gio.DBusSignalFlags.NONE, (_c, _sender, _path, _iface, _signal, params) => {
            const [iface, changed] = params.deepUnpack();
            if (iface === 'vibeos.Shell' && 'AodShowing' in changed)
                announced.push(changed.AodShowing.deepUnpack());
        });
    const get = async () => {
        const reply = await client.call('vibeos.Shell', '/vibeos/Shell', 'org.freedesktop.DBus.Properties', 'Get',
            new GLib.Variant('(ss)', ['vibeos.Shell', 'AodShowing']), new GLib.VariantType('(v)'),
            Gio.DBusCallFlags.NO_AUTO_START, 2000, null);
        return reply.deepUnpack()[0].deepUnpack();
    };
    for (let i = 0; i < 50; i++) {
        const [owned] = (await client.call('org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus',
            'NameHasOwner', new GLib.Variant('(s)', ['vibeos.Shell']), null, Gio.DBusCallFlags.NONE, -1, null))
            .deepUnpack();
        if (owned)
            break;
        await wait(20);
    }

    check('before the power: false', await get() === false);
    power._state = State.AWAKE;
    service.setPower(power);
    check('awake: false', await get() === false);
    power._state = State.DOZING;
    power.emit('state-changed');
    await wait(100);
    check('the AOD: true', await get() === true);
    power._state = State.AWAKE;
    power.emit('state-changed');
    power._state = State.ASLEEP;
    power.emit('state-changed');
    await wait(100);
    check('awake, then black: false', await get() === false);
    power._state = State.DOZING;
    power.emit('state-changed');
    power.emit('state-changed');
    await wait(100);
    check('each change announced once', JSON.stringify(announced) === '[true,false,true]', JSON.stringify(announced));

    service.destroy();
    check('the service gone: its handler too', power.handlerCount === 0, `${power.handlerCount}`);
    await wait(100);
    let gone = false;
    try {
        await get();
    } catch (e) {
        gone = e instanceof GLib.Error;
    }
    check('the service gone: no answer (the sleep daemon then sets no clock alarm)', gone);
    power.emit('state-changed');
}

const loop = new GLib.MainLoop(null, false);
(async () => {
    await panels();
    await showing();
})().catch(e => {
    failed++;
    logError(e);
}).finally(() => loop.quit());
loop.run();
print(failed ? `${failed} FAILED` : 'all passed');
System.exit(failed ? 1 : 0);
