// gestures.js's app: a window like a phone app's (maximized by the shell, not fullscreen). Says "client up" once its
// window is shown; quits on any line on stdin, or when its window is closed.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Gtk from 'gi://Gtk?version=4.0';

const app = new Gtk.Application({application_id: 'test.atoll.Gestures'});
app.connect('activate', () => {
    const win = new Gtk.ApplicationWindow({application: app, title: 'atoll-gestures'});
    win.set_child(new Gtk.Label({label: 'atoll-gestures', vexpand: true, hexpand: true}));
    win.present();
    print('client up');
    const input = new Gio.DataInputStream({base_stream: new Gio.UnixInputStream({fd: 0})});
    input.read_line_async(GLib.PRIORITY_DEFAULT, null, () => app.quit());
});
app.run([]);
