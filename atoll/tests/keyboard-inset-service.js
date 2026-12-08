// The keyboard inset's D-Bus service (shell-atoll/keyboardinset-service.js) on a session bus of its own, called from
// a second connection as Priel's client would. Plain gjs, no GNOME Shell: run by keyboard-inset-service.sh.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import System from 'system';

import {BUS_NAME, CURVE_IN_QUAD, CURVE_OUT_QUAD, INTERFACE, KeyboardInsetService, OBJECT_PATH, XML, bezierAt}
    from '../shell-atoll/keyboardinset-service.js';

const [priel] = ARGV;
let fails = 0;
const check = (what, ok, detail = '') => {
    print(`${ok ? 'ok  ' : 'FAIL'} ${what}${ok ? '' : ` ${detail}`}`);
    if (!ok)
        fails++;
};
const loop = new GLib.MainLoop(null, false);
const until = (done, ms = 5000) => new Promise((resolve, reject) => {
    const end = GLib.get_monotonic_time() + ms * 1000;
    GLib.timeout_add(GLib.PRIORITY_DEFAULT, 10, () => {
        if (done()) {
            resolve();
            return GLib.SOURCE_REMOVE;
        }
        if (GLib.get_monotonic_time() > end) {
            reject(new Error('timed out'));
            return GLib.SOURCE_REMOVE;
        }
        return GLib.SOURCE_CONTINUE;
    });
});
const bytes = file => new TextDecoder().decode(GLib.file_get_contents(file)[1]);

async function main() {
    // the contract is Priel's file: the same interface, once its comments are gone
    const strip = xml => xml.replace(/<!--[\s\S]*?-->/g, '').replace(/<\?xml[^>]*\?>/, '').replace(/<!DOCTYPE[\s\S]*?>\s*(?=<node>)/, '')
        .replace(/\s+/g, '');
    check('the service exports Priel\'s interface', strip(XML) === strip(bytes(priel)));

    // the curves are the keyboard's own quadratic easings
    let worst = 0;
    for (let i = 0; i <= 20; i++) {
        const t = i / 20;
        worst = Math.max(worst, Math.abs(bezierAt(CURVE_OUT_QUAD, t) - (2 * t - t * t)), Math.abs(bezierAt(CURVE_IN_QUAD, t) - t * t));
    }
    check('the curves are EASE_OUT_QUAD and EASE_IN_QUAD', worst < 1e-6, `(off by ${worst})`);

    let changes = 0;
    const service = new KeyboardInsetService(() => changes++);
    service.start(Gio.DBus.session);
    const owner = Gio.bus_own_name_on_connection(Gio.DBus.session, BUS_NAME, Gio.BusNameOwnerFlags.NONE, null, null);

    // a second connection to the same bus, as the client
    const address = Gio.dbus_address_get_for_bus_sync(Gio.BusType.SESSION, null);
    const client = Gio.DBusConnection.new_for_address_sync(address,
        Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION, null, null);
    const call = (method, args, type, connection = client) => new Promise((resolve, reject) => {
        connection.call(BUS_NAME, OBJECT_PATH, INTERFACE, method, args, null, Gio.DBusCallFlags.NONE, 5000, null,
            (c, res) => {
                try {
                    resolve(c.call_finish(res));
                } catch (e) {
                    reject(e);
                }
            });
    });
    const get = async () => (await new Promise((resolve, reject) => client.call(BUS_NAME, OBJECT_PATH,
        'org.freedesktop.DBus.Properties', 'Get', new GLib.Variant('(ss)', [INTERFACE, 'Height']), null,
        Gio.DBusCallFlags.NONE, 5000, null, (c, res) => {
            try {
                resolve(c.call_finish(res));
            } catch (e) {
                reject(e);
            }
        }))).recursiveUnpack()[0];

    check('Height is 0 before the keyboard has been up', await get() === 0);

    // the signal comes first, then the property
    const seen = [];
    client.signal_subscribe(BUS_NAME, null, null, OBJECT_PATH, null, Gio.DBusSignalFlags.NONE,
        (c, sender, path, iface, name, params) => {
            seen.push(name === 'PropertiesChanged'
                ? ['PropertiesChanged', params.recursiveUnpack()[1]]
                : [name, params.recursiveUnpack()]);
        });
    const before = GLib.get_monotonic_time();
    service.publish(0, 420, GLib.get_monotonic_time(), 150, CURVE_OUT_QUAD);
    await until(() => seen.length >= 2);
    const [animation, changed] = seen;
    check('Animation is emitted before PropertiesChanged', animation[0] === 'Animation' && changed[0] === 'PropertiesChanged',
        JSON.stringify(seen));
    const [from, to, start, duration, curve] = animation[1];
    check('Animation carries from, to, start_time (CLOCK_MONOTONIC µs), duration and the curve',
        from === 0 && to === 420 && start >= before && start <= GLib.get_monotonic_time() && duration === 150 &&
        JSON.stringify(curve) === JSON.stringify(CURVE_OUT_QUAD), JSON.stringify(animation[1]));
    check('PropertiesChanged carries Height', changed[1].Height === 420, JSON.stringify(changed));
    check('Height reads 420 after it', await get() === 420);
    service.publish(420, 0, GLib.get_monotonic_time(), 150, CURVE_IN_QUAD);
    await until(() => seen.length >= 4);
    check('hiding takes Height back to 0', await get() === 0);

    // Register and Unregister are counted per caller
    const reg = id => call('Register', new GLib.Variant('(s)', [id]));
    const unreg = id => call('Unregister', new GLib.Variant('(s)', [id]));
    await reg('eu.example.Chat');
    await reg('eu.example.Chat');
    check('a registered app id is known', service.registrations.has('eu.example.Chat'));
    check('an app id nobody registered is not', !service.registrations.has('eu.example.Other'));
    await unreg('eu.example.Chat');
    check('two Register calls need two Unregister calls', service.registrations.has('eu.example.Chat'));
    await unreg('eu.example.Chat');
    check('the second Unregister ends it', !service.registrations.has('eu.example.Chat'));
    await unreg('eu.example.Chat');
    await reg('eu.example.Chat');
    await unreg('eu.example.Chat');
    check('an Unregister with no Register before it does not count against the next one',
        !service.registrations.has('eu.example.Chat'));
    check('every Register and Unregister told the shell', changes === 7, `(${changes})`);

    // a registration ends with its caller's bus connection, and only that caller's
    const crashing = Gio.DBusConnection.new_for_address_sync(address,
        Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION, null, null);
    await call('Register', new GLib.Variant('(s)', ['eu.example.Crashes']), null, crashing);
    await call('Register', new GLib.Variant('(s)', ['eu.example.Crashes']), null, crashing);
    await reg('eu.example.Crashes');
    await reg('eu.example.Stays');
    changes = 0;
    crashing.close_sync(null);
    await until(() => changes > 0);
    check('a caller\'s registrations end when its bus name vanishes, whatever their count',
        service.registrations.has('eu.example.Crashes'), '(the other caller still holds it)');
    await unreg('eu.example.Crashes');
    check('...and another caller\'s stay', !service.registrations.has('eu.example.Crashes') &&
        service.registrations.has('eu.example.Stays'));

    service.stop();
    Gio.bus_unown_name(owner);
    loop.quit();
}

main().catch(e => {
    printerr(`FAIL ${e}\n${e.stack}`);
    fails++;
}).finally(() => {
    print(fails ? `${fails} FAILED` : 'all ok');
    System.exit(fails ? 1 : 0);
});
loop.run();
