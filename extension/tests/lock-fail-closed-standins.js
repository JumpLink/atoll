// lock-fail-closed-standins.js (lock-fail-closed.sh runs it beside the shell): gnome-session's org.gnome.SessionManager
// on the session bus, its Logout calls written to the file ARGV[0] (one line each: the mode); and with ARGV[1] "docked",
// systemd's org.freedesktop.systemd1 on the system bus, saying gnome-desktop.service is active (dock.js's
// isDesktopSession()), each unit asked for written to ARGV[0].systemd.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

const [logoutLog, kind] = ARGV;
// the exported objects, kept: one only a block holds is collected, and its path is gone from the bus
const exported = [];

function append(path, line) {
    const stream = Gio.File.new_for_path(path).append_to(Gio.FileCreateFlags.NONE, null);
    stream.write_all(new TextEncoder().encode(`${line}\n`), null);
    stream.close(null);
}

const SESSION_IFACE = `<node>
  <interface name="org.gnome.SessionManager">
    <method name="Logout"><arg type="u" direction="in"/></method>
    <method name="Inhibit">
      <arg type="s" direction="in"/><arg type="u" direction="in"/><arg type="s" direction="in"/>
      <arg type="u" direction="in"/><arg type="u" direction="out"/>
    </method>
    <method name="Uninhibit"><arg type="u" direction="in"/></method>
    <method name="IsInhibited"><arg type="u" direction="in"/><arg type="b" direction="out"/></method>
  </interface>
</node>`;

const session = Gio.DBusExportedObject.wrapJSObject(SESSION_IFACE, {
    Logout(mode) {
        append(logoutLog, mode);
    },
    Inhibit: () => 1,
    Uninhibit() {},
    IsInhibited: () => false,
});
session.export(Gio.DBus.session, '/org/gnome/SessionManager');
exported.push(session);
Gio.bus_own_name_on_connection(Gio.DBus.session, 'org.gnome.SessionManager', Gio.BusNameOwnerFlags.NONE, null, null);

if (kind === 'docked') {
    const SYSTEMD_IFACE = `<node>
      <interface name="org.freedesktop.systemd1.Manager">
        <method name="GetUnit"><arg type="s" direction="in"/><arg type="o" direction="out"/></method>
      </interface>
    </node>`;
    const UNIT_IFACE = `<node>
      <interface name="org.freedesktop.systemd1.Unit">
        <property name="ActiveState" type="s" access="read"/>
      </interface>
    </node>`;
    const UNIT = '/org/freedesktop/systemd1/unit/gnome_2ddesktop_2eservice';
    const manager = Gio.DBusExportedObject.wrapJSObject(SYSTEMD_IFACE, {
        GetUnit(name) {
            append(`${logoutLog}.systemd`, name);
            if (name !== 'gnome-desktop.service')
                throw new Error(`Unit ${name} not loaded.`);
            return UNIT;
        },
    });
    manager.export(Gio.DBus.system, '/org/freedesktop/systemd1');
    const unit = Gio.DBusExportedObject.wrapJSObject(UNIT_IFACE, {ActiveState: 'active'});
    unit.export(Gio.DBus.system, UNIT);
    exported.push(manager, unit);
    Gio.bus_own_name_on_connection(Gio.DBus.system, 'org.freedesktop.systemd1', Gio.BusNameOwnerFlags.NONE, null, null);
}

new GLib.MainLoop(null, false).run();
