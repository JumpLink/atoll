// An app of idle-inhibit-shell.js's: a GTK 4 window whose application id matches a desktop file of the test's.
//   notes  a window, nothing else
//   game   holds org.freedesktop.ScreenSaver's Inhibit from the start, as a game engine does (its own name for itself)
//   video  the Video Player's calls (apps/video/main.c): GTK's idle inhibitor while a film plays, and an MPRIS player
//          (org.mpris.MediaPlayer2.vibeos.Video, DesktopEntry vibeos.Video) that says Playing; vibeos.Rig's Sound on
//          its bus name turns the film into sound: the idle inhibitor let go, the player Playing
// Each window is maximized, as an app on a phone fills the screen.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Gtk from 'gi://Gtk?version=4.0';
import System from 'system';

const mode = ARGV[0];
const ID = {notes: 'vibeos.RigNotes', game: 'vibeos.RigGame', video: 'vibeos.Video'}[mode];
const app = new Gtk.Application({application_id: ID, flags: Gio.ApplicationFlags.NON_UNIQUE});

const ROOT_XML = `<node><interface name="org.mpris.MediaPlayer2">
  <property name="DesktopEntry" type="s" access="read"/><property name="Identity" type="s" access="read"/>
</interface></node>`;
const PLAYER_XML = `<node><interface name="org.mpris.MediaPlayer2.Player">
  <property name="PlaybackStatus" type="s" access="read"/></interface></node>`;
const RIG_XML = `<node><interface name="vibeos.Rig"><method name="Sound"/></interface></node>`;
// what is exported stays referenced for the app's life (an exported object that is collected leaves the bus)
const keep = [];

app.connect('activate', () => {
    const win = new Gtk.ApplicationWindow({application: app, title: mode, default_width: 360, default_height: 640});
    win.set_child(new Gtk.Label({label: mode}));
    win.maximize();
    win.present();
    const bus = app.get_dbus_connection();
    if (mode === 'game') {
        bus.call('org.freedesktop.ScreenSaver', '/org/freedesktop/ScreenSaver', 'org.freedesktop.ScreenSaver', 'Inhibit',
            new GLib.Variant('(ss)', ['Rig Engine', 'Game running']), new GLib.VariantType('(u)'),
            Gio.DBusCallFlags.NONE, 5000, null, (o, res) => {
                try {
                    o.call_finish(res);
                } catch (e) {
                    printerr(`game: Inhibit: ${e.message}`);
                    System.exit(1);
                }
            });
    } else if (mode === 'video') {
        let cookie = app.inhibit(win, Gtk.ApplicationInhibitFlags.IDLE, 'Playing a video');
        const root = Gio.DBusExportedObject.wrapJSObject(ROOT_XML, {
            get DesktopEntry() {
                return ID;
            },
            get Identity() {
                return 'Video Player';
            },
        });
        root.export(bus, '/org/mpris/MediaPlayer2');
        const player = Gio.DBusExportedObject.wrapJSObject(PLAYER_XML, {
            get PlaybackStatus() {
                return 'Playing';
            },
        });
        player.export(bus, '/org/mpris/MediaPlayer2');
        Gio.bus_own_name_on_connection(bus, 'org.mpris.MediaPlayer2.vibeos.Video', Gio.BusNameOwnerFlags.NONE,
            null, null);
        const rig = Gio.DBusExportedObject.wrapJSObject(RIG_XML, {
            Sound() {
                if (cookie)
                    app.uninhibit(cookie);
                cookie = 0;
            },
        });
        rig.export(bus, '/vibeos/Rig');
        keep.push(root, player, rig);
        Gio.bus_own_name_on_connection(bus, ID, Gio.BusNameOwnerFlags.NONE, null, null);
    }
});
app.run([]);
