// bootloader.sh's stand-in for logind on the test's own system bus: it answers what GNOME Shell asks about restarting and
// writes every SetRebootParameter and Reboot it is called with to $XDG_RUNTIME_DIR/login1.log. Nothing reboots.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

const IFACE = `<node><interface name="org.freedesktop.login1.Manager">
  <method name="CanReboot"><arg type="s" direction="out"/></method>
  <method name="CanPowerOff"><arg type="s" direction="out"/></method>
  <method name="CanSuspend"><arg type="s" direction="out"/></method>
  <method name="CanRebootToBootLoaderMenu"><arg type="s" direction="out"/></method>
  <method name="SetRebootParameter"><arg type="s" direction="in"/></method>
  <method name="Reboot"><arg type="b" direction="in"/></method>
</interface></node>`;

const log = line => {
    const file = Gio.File.new_for_path(`${GLib.get_user_runtime_dir()}/login1.log`);
    const out = file.append_to(Gio.FileCreateFlags.NONE, null);
    out.write_all(new TextEncoder().encode(`${line}\n`), null);
    out.close(null);
};
const impl = {
    CanReboot: () => ['yes'],
    CanPowerOff: () => ['yes'],
    CanSuspend: () => ['yes'],
    CanRebootToBootLoaderMenu: () => ['na'],
    SetRebootParameter: p => log(`SetRebootParameter ${p}`),
    Reboot: i => log(`Reboot ${i}`),
};
const loop = new GLib.MainLoop(null, false);
const manager = Gio.DBusExportedObject.wrapJSObject(IFACE, impl);
Gio.bus_own_name(Gio.BusType.SYSTEM, 'org.freedesktop.login1', Gio.BusNameOwnerFlags.NONE,
    connection => manager.export(connection, '/org/freedesktop/login1'),
    () => print('login1 stand-in: ready'),
    () => {
        printerr('login1 stand-in: cannot own org.freedesktop.login1');
        loop.quit();
    });
loop.run();
