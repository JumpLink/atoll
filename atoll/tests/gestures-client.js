// gestures.js's app (its title is the first argument, atoll-gestures by default): a window like a phone app's (maximized by the shell, not fullscreen). Says "client up" once its
// window is shown; quits on any line on stdin, or when its window is closed.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Gtk from 'gi://Gtk?version=4.0';

const name = ARGV[0] ?? 'atoll-gestures';
const app = new Gtk.Application({application_id: `test.atoll.${name.replace(/[^A-Za-z0-9]/g, '')}`});
app.connect('activate', () => {
    const win = new Gtk.ApplicationWindow({application: app, title: name});
    win.set_child(new Gtk.Label({label: name, vexpand: true, hexpand: true}));
    win.present();
    print('client up');
    const input = new Gio.DataInputStream({base_stream: new Gio.UnixInputStream({fd: 0})});
    input.read_line_async(GLib.PRIORITY_DEFAULT, null, () => app.quit());
});
app.run([]);
