// session-mode.sh's stand-in for GNOME's standalone gcr-prompter, run as a process named gcr-prompter on the shell's
// session bus before the shell starts: it owns org.gnome.keyring.SystemPrompter without allowing replacement, as
// gcr-prompter does when gnome-keyring D-Bus-starts it for an early prompt (on the 6T, seconds after the login, before
// the shell's own prompter had the name; its password window then opened over the apps).
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

const loop = new GLib.MainLoop(null, false);
Gio.bus_own_name(Gio.BusType.SESSION, 'org.gnome.keyring.SystemPrompter', Gio.BusNameOwnerFlags.NONE, null,
    () => print('prompter stand-in: ready'),
    () => {
        printerr('prompter stand-in: lost org.gnome.keyring.SystemPrompter');
        loop.quit();
    });
loop.run();
