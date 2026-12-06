// session-mode.sh's stand-in for GDM on the test's own system bus: GNOME Shell has a lock screen only when GDM answers
// its Version (LoginManager.canLock()), and Atoll's session starts on that lock screen. With CHASSIS set (handset on a
// phone) it stands in for systemd-hostnamed too: GNOME Shell Mobile takes its phone layout (the extra small size class)
// only for a handheld chassis or in touch mode.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

const IFACE = `<node><interface name="org.gnome.DisplayManager.Manager">
  <property name="Version" type="s" access="read"/>
</interface></node>`;

const loop = new GLib.MainLoop(null, false);
const manager = Gio.DBusExportedObject.wrapJSObject(IFACE, {Version: '51.0'});
Gio.bus_own_name(Gio.BusType.SYSTEM, 'org.gnome.DisplayManager', Gio.BusNameOwnerFlags.NONE,
    connection => manager.export(connection, '/org/gnome/DisplayManager/Manager'),
    () => print('gdm stand-in: ready'),
    () => {
        printerr('gdm stand-in: cannot own org.gnome.DisplayManager');
        loop.quit();
    });
const chassis = GLib.getenv('CHASSIS');
if (chassis) {
    const HOSTNAME = `<node><interface name="org.freedesktop.hostname1">
  <property name="Chassis" type="s" access="read"/>
</interface></node>`;
    const hostname = Gio.DBusExportedObject.wrapJSObject(HOSTNAME, {Chassis: chassis});
    Gio.bus_own_name(Gio.BusType.SYSTEM, 'org.freedesktop.hostname1', Gio.BusNameOwnerFlags.NONE,
        connection => hostname.export(connection, '/org/freedesktop/hostname1'), null,
        () => printerr('gdm stand-in: cannot own org.freedesktop.hostname1'));
}
loop.run();
