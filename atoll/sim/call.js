// call.js METHOD [ARG…], inside the simulator's container: one call to org.atoll.Sim (control.js) on the shell's
// session bus, the arguments typed by the interface, the reply (a string, JSON as a rule) on stdout.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import system from 'system';

import {IFACE} from './iface.js';

const [name, ...args] = ARGV;
const info = Gio.DBusNodeInfo.new_for_xml(IFACE).interfaces[0];
const method = info.lookup_method(name ?? '');
if (!method) {
    printerr(`atoll-sim: no method ${name}; these: ${info.methods.map(m => m.name).join(' ')}`);
    system.exit(2);
}
if (args.length !== method.in_args.length) {
    printerr(`atoll-sim: ${name} takes ${method.in_args.map(a => `${a.name}:${a.signature}`).join(' ') || 'nothing'}`);
    system.exit(2);
}
const values = method.in_args.map((a, i) => a.signature === 's' ? args[i] : Number(args[i]));
const params = new GLib.Variant(`(${method.in_args.map(a => a.signature).join('')})`, values);
try {
    const reply = Gio.DBus.session.call_sync('org.atoll.Sim', '/org/atoll/Sim', 'org.atoll.Sim', name, params, null,
        Gio.DBusCallFlags.NONE, 180000, null);
    if (method.out_args.length)
        print(reply.deepUnpack()[0]);
} catch (e) {
    printerr(`atoll-sim: ${name}: ${e.message.replace(/^GDBus\.Error:org\.atoll\.Sim\.Error: /, '')}`);
    system.exit(1);
}
