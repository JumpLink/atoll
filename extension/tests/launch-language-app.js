// An app of launch-language.js's: a GTK 4 app of one window, as Files and Notes are on the phone. Its application id
// matches a desktop file of the test's, whose Name is translated (Files: Dateien; Notes: Notizen). One instance: a
// second start, or an activation through its bus name, reaches the running one, which brings its window to the front
// and makes no new one.
//   files  vibeos.RigFiles, started by D-Bus activation (DBusActivatable, as Files is: --gapplication-service)
//   notes  vibeos.RigNotes, started by its Exec line
// Each activation is said on stdout ("app: <id> activated, <n> windows").
import Gio from 'gi://Gio';
import Gtk from 'gi://Gtk?version=4.0';
import System from 'system';

const mode = ARGV[0];
const ID = {files: 'vibeos.RigFiles', notes: 'vibeos.RigNotes'}[mode];
const app = new Gtk.Application({application_id: ID, flags: Gio.ApplicationFlags.DEFAULT_FLAGS});

app.connect('activate', () => {
    let win = app.get_active_window();
    if (!win) {
        win = new Gtk.ApplicationWindow({application: app, title: mode, default_width: 360, default_height: 640});
        win.set_child(new Gtk.Label({label: mode}));
        win.maximize();
    }
    win.present();
    print(`app: ${ID} activated, ${app.get_windows().length} windows`);
});
app.run([System.programInvocationName, ...ARGV.slice(1)]);
