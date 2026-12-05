// idleinhibit.js against a stand-in gnome-session (org.gnome.SessionManager: Inhibit, Uninhibit, GetInhibitors and
// its Inhibitor objects) and a stand-in MPRIS player, on a bus of the test's own (idle-inhibit.sh). The shell's app
// system, window tracker and focus are stand-ins; a process's control groups are the test's.
//
//   pid      a PID's app from its systemd scope (app-gnome-<id>-<pid>.scope, \x2d unescaped; a Flatpak's), else the
//            window tracker's; none
//   proxy    org.freedesktop.ScreenSaver: Inhibit forwarded to gnome-session in the caller's app's name (not the
//            name it gives), with the idle flag; a cookie of its own; UnInhibit by another caller refused; by the
//            caller, let go; a caller that leaves the bus, all of its let go; GetActive not supported
//   rule     a game's inhibitor (through the proxy): the screen stays on with the game in front; another app in front,
//            or home: ignored; in front again: counts. A film's (GTK's, with its app id) behind another app: counts
//            while its MPRIS player is Playing, not once it is Paused. The Phone's, Navi's and the shell's own count
//            wherever they are; one of no app the shell knows counts (as before)
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import System from 'system';

import {apps, windows, pidApps, display, tracker} from './stand-ins.js';

let failures = 0;
function check(name, ok, detail = '') {
    print(`${ok ? 'PASS' : 'FAIL'} ${name}${ok ? '' : ` (${detail})`}`);
    if (!ok)
        failures++;
}
const SLOW = GLib.getenv('VIBEOS_TEST_EMULATED') ? 4 : 1;
const settle = () => {
    while (GLib.MainContext.default().iteration(false))
        ;
};
async function until(cond, ms = 2000) {
    const end = GLib.get_monotonic_time() + ms * SLOW * 1000;
    for (;;) {
        settle();
        if (cond())
            return true;
        if (GLib.get_monotonic_time() > end)
            return false;
        await new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, 20, () => {
            resolve();
            return GLib.SOURCE_REMOVE;
        }));
    }
}
async function stays(cond, ms = 300) {
    await until(() => false, ms);
    return cond();
}

// ---- gnome-session ----------------------------------------------------------------------------------------------
const bus = Gio.DBus.session;
const SM_XML = `<node><interface name="org.gnome.SessionManager">
  <method name="Inhibit"><arg type="s" direction="in"/><arg type="u" direction="in"/><arg type="s" direction="in"/>
    <arg type="u" direction="in"/><arg type="u" direction="out"/></method>
  <method name="Uninhibit"><arg type="u" direction="in"/></method>
  <method name="GetInhibitors"><arg type="ao" direction="out"/></method>
  <signal name="InhibitorAdded"><arg type="o"/></signal><signal name="InhibitorRemoved"><arg type="o"/></signal>
</interface></node>`;
const INHIBITOR_XML = `<node><interface name="org.gnome.SessionManager.Inhibitor">
  <method name="GetAppId"><arg type="s" direction="out"/></method>
  <method name="GetFlags"><arg type="u" direction="out"/></method>
  <method name="GetReason"><arg type="s" direction="out"/></method>
</interface></node>`;
const session = {next: 0, inhibitors: new Map()};    // cookie: {app, flags, reason, path, object, sender}
const smObject = Gio.DBusExportedObject.wrapJSObject(SM_XML, {
    InhibitAsync([app, , reason, flags], invocation) {
        const cookie = ++session.next;
        const path = `/org/gnome/SessionManager/Inhibitor${cookie}`;
        const object = Gio.DBusExportedObject.wrapJSObject(INHIBITOR_XML, {
            GetAppId: () => app, GetFlags: () => flags, GetReason: () => reason,
        });
        object.export(bus, path);
        session.inhibitors.set(cookie, {app, flags, reason, path, object, sender: invocation.get_sender()});
        invocation.return_value(new GLib.Variant('(u)', [cookie]));
        smObject.emit_signal('InhibitorAdded', new GLib.Variant('(o)', [path]));
    },
    UninhibitAsync([cookie], invocation) {
        const i = session.inhibitors.get(cookie);
        if (i) {
            session.inhibitors.delete(cookie);
            i.object.unexport();
            smObject.emit_signal('InhibitorRemoved', new GLib.Variant('(o)', [i.path]));
        }
        invocation.return_value(null);
    },
    GetInhibitors: () => [...session.inhibitors.values()].map(i => i.path),
});
smObject.export(bus, '/org/gnome/SessionManager');
await new Promise(resolve => Gio.bus_own_name_on_connection(bus, 'org.gnome.SessionManager', Gio.BusNameOwnerFlags.NONE,
    () => resolve(), null));
const held = () => [...session.inhibitors.values()];

// a connection of its own on the test's bus: another process, as the bus sees it
function client() {
    return Gio.DBusConnection.new_for_address_sync(GLib.getenv('DBUS_SESSION_BUS_ADDRESS'),
        Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION, null, null);
}
function callOn(connection, name, path, iface, method, params, type) {
    return new Promise((resolve, reject) => connection.call(name, path, iface, method, params,
        type ? new GLib.VariantType(type) : null, Gio.DBusCallFlags.NONE, 5000, null, (o, res) => {
            try {
                resolve(o.call_finish(res).deepUnpack());
            } catch (e) {
                reject(e);
            }
        }));
}
const ss = (connection, method, params, type) => callOn(connection, 'org.freedesktop.ScreenSaver',
    '/org/freedesktop/ScreenSaver', 'org.freedesktop.ScreenSaver', method, params, type);

const m = await import('./idleinhibit.js');
const MYPID = new Gio.Credentials().get_unix_pid();

// ---- pid --------------------------------------------------------------------------------------------------------
apps.add('org.godotengine.Game');
apps.add('vibeos.Some-Game');
apps.add('vibeos.Video');
apps.add('vibeos.Browser');
apps.add('vibeos.Navi');
apps.add('vibeos.Dialer');
let cgroup = '';
m.cgroups.of = () => cgroup;
cgroup = '0::/user.slice/user-1000.slice/user@1000.service/app.slice/app-gnome-org.godotengine.Game-4242.scope\n';
check('pid: a game GNOME Shell started, from its scope', m.appIdOfPid(4242) === 'org.godotengine.Game', m.appIdOfPid(4242));
cgroup = '0::/user.slice/user-1000.slice/user@1000.service/app.slice/app-gnome-vibeos.Some\\x2dGame-77.scope\n';
check('pid: a "-" in the id (systemd\'s \\x2d)', m.appIdOfPid(77) === 'vibeos.Some-Game', m.appIdOfPid(77));
cgroup = '0::/user.slice/user-1000.slice/user@1000.service/app.slice/app-flatpak-org.example.Unknown-9.scope\n';
check('pid: a Flatpak the shell does not list: its id all the same', m.appIdOfPid(9) === 'org.example.Unknown',
    m.appIdOfPid(9));
cgroup = '0::/user.slice/user-1000.slice/session-2.scope\n';
pidApps.set(55, 'vibeos.Browser');
check('pid: no app scope: the window tracker\'s app', m.appIdOfPid(55) === 'vibeos.Browser', m.appIdOfPid(55));
check('pid: neither: none', m.appIdOfPid(56) === null, m.appIdOfPid(56));

// ---- proxy ------------------------------------------------------------------------------------------------------
const service = new m.ScreenSaverService(bus);
service.own();
await until(() => false, 200);
const game = client();
cgroup = `0::/user.slice/user-1000.slice/user@1000.service/app.slice/app-gnome-org.godotengine.Game-${MYPID}.scope\n`;
const [gameCookie] = await ss(game, 'Inhibit', new GLib.Variant('(ss)', ['Godot Engine', 'Game running']), '(u)');
check('proxy: Inhibit forwarded in the caller\'s app\'s name, the idle flag, the reason', held().length === 1 &&
    held()[0].app === 'org.godotengine.Game' && held()[0].flags === 8 && held()[0].reason === 'Game running',
JSON.stringify(held().map(i => [i.app, i.flags, i.reason])));
check('proxy: a cookie of its own', gameCookie > 0, `${gameCookie}`);
const other = client();
let refused = false;
try {
    await ss(other, 'UnInhibit', new GLib.Variant('(u)', [gameCookie]), null);
} catch {
    refused = true;
}
check('proxy: UnInhibit by another caller: refused, kept', refused && held().length === 1, `${refused} ${held().length}`);
let unsupported = false;
try {
    await ss(other, 'GetActive', null, '(b)');
} catch (e) {
    unsupported = /NotSupported/.test(e.message);
}
check('proxy: GetActive not supported (as GNOME\'s proxy)', unsupported);
await ss(game, 'UnInhibit', new GLib.Variant('(u)', [gameCookie]), null);
check('proxy: UnInhibit by the caller: let go', await until(() => held().length === 0), `${held().length}`);
cgroup = '0::/user.slice/user-1000.slice/session-2.scope\n';
await ss(game, 'Inhibit', new GLib.Variant('(ss)', ['Some Engine', 'playing']), '(u)');
check('proxy: a caller of no app the shell knows: the name it gives', held().length === 1 &&
    held()[0].app === 'Some Engine', JSON.stringify(held().map(i => i.app)));
// its window comes up after it asked (a game asks as it starts): asked again in its app's name, the first let go
check('proxy: ... the window tracker followed meanwhile', tracker.handlers('tracked-windows-changed') === 1,
    `${tracker.handlers('tracked-windows-changed')}`);
tracker.emit('tracked-windows-changed');
check('proxy: ... no window of it yet: as it was', await stays(() => held().length === 1 &&
    held()[0].app === 'Some Engine', 300), JSON.stringify(held().map(i => i.app)));
pidApps.set(MYPID, 'vibeos.Video');
tracker.emit('tracked-windows-changed');
check('proxy: ... its window up: in its app\'s name, one inhibitor', await until(() => held().length === 1 &&
    held()[0].app === 'vibeos.Video'), JSON.stringify(held().map(i => i.app)));
check('proxy: ... and the tracker no longer followed', await until(() => {
    tracker.emit('tracked-windows-changed');
    return tracker.handlers('tracked-windows-changed') === 0;
}), `${tracker.handlers('tracked-windows-changed')}`);
pidApps.delete(MYPID);
game.close_sync(null);
check('proxy: the caller leaves the bus: its inhibitor let go', await until(() => held().length === 0), `${held().length}`);

// ---- rule -------------------------------------------------------------------------------------------------------
const win = (app) => ({app});
const browser = win('vibeos.Browser');
const gameWin = win('org.godotengine.Game');
windows.push(browser, gameWin);
display.focus(gameWin);
const rule = new m.IdleInhibitors(bus);
let changes = 0;
rule.connectObject('changed', () => changes++, rule);
check('rule: no inhibitor: the screen times out', await stays(() => !rule.inhibited));
const game2 = client();
cgroup = `0::/user.slice/user-1000.slice/user@1000.service/app.slice/app-gnome-org.godotengine.Game-${MYPID}.scope\n`;
const [c2] = await ss(game2, 'Inhibit', new GLib.Variant('(ss)', ['Godot Engine', 'Game running']), '(u)');
check('rule: the game in front holds one: the screen stays on', await until(() => rule.inhibited), rule.describe());
display.focus(browser);
check('rule: another app in front: the game\'s ignored', await until(() => !rule.inhibited), rule.describe());
check('rule: ... said so', /org\.godotengine\.Game \(in the background: ignored\)/.test(rule.describe()), rule.describe());
display.focus(null);
check('rule: home in front: still ignored', await stays(() => !rule.inhibited), rule.describe());
display.focus(gameWin);
check('rule: the game in front again: counts', await until(() => rule.inhibited), rule.describe());
await ss(game2, 'UnInhibit', new GLib.Variant('(u)', [c2]), null);
check('rule: the game lets go: none', await until(() => !rule.inhibited), rule.describe());

// a film behind another app, its inhibitor GTK's (gnome-session's, with its app id), its player MPRIS's
const film = client();
await callOn(film, 'org.gnome.SessionManager', '/org/gnome/SessionManager', 'org.gnome.SessionManager', 'Inhibit',
    new GLib.Variant('(susu)', ['vibeos.Video', 0, 'Playing', 8]), '(u)');
display.focus(browser);
check('rule: a film\'s inhibitor in the background, no player: ignored', await stays(() => !rule.inhibited, 400),
    rule.describe());
// its two interfaces, each an object of its own on the path (an exported object has one interface)
const ROOT_XML = `<node><interface name="org.mpris.MediaPlayer2">
  <property name="DesktopEntry" type="s" access="read"/></interface></node>`;
const PLAYER_XML = `<node><interface name="org.mpris.MediaPlayer2.Player">
  <property name="PlaybackStatus" type="s" access="read"/></interface></node>`;
const playerState = {status: 'Playing'};
const root = Gio.DBusExportedObject.wrapJSObject(ROOT_XML, {
    get DesktopEntry() {
        return 'vibeos.Video';
    },
});
root.export(film, '/org/mpris/MediaPlayer2');
const player = Gio.DBusExportedObject.wrapJSObject(PLAYER_XML, {
    get PlaybackStatus() {
        return playerState.status;
    },
});
player.export(film, '/org/mpris/MediaPlayer2');
await new Promise(resolve => Gio.bus_own_name_on_connection(film, 'org.mpris.MediaPlayer2.vibeosvideo',
    Gio.BusNameOwnerFlags.NONE, () => resolve(), null));
check('rule: its player Playing: counts behind another app', await until(() => rule.inhibited), rule.describe());
playerState.status = 'Paused';
player.emit_property_changed('PlaybackStatus', new GLib.Variant('s', 'Paused'));
player.flush();
check('rule: Paused: ignored again', await until(() => !rule.inhibited), rule.describe());
playerState.status = 'Playing';
player.emit_property_changed('PlaybackStatus', new GLib.Variant('s', 'Playing'));
player.flush();
check('rule: Playing again: counts', await until(() => rule.inhibited), rule.describe());
film.close_sync(null);
for (const i of held())                         // the stand-in does not follow a caller off the bus
    await callOn(bus, 'org.gnome.SessionManager', '/org/gnome/SessionManager', 'org.gnome.SessionManager', 'Uninhibit',
        new GLib.Variant('(u)', [Number(i.path.match(/[0-9]+$/)[0])]), null);
check('rule: the film gone: none', await until(() => !rule.inhibited), rule.describe());

// the ones that count wherever they are
for (const app of ['vibeos.Navi', 'vibeos.Dialer', 'org.gnome.Shell', 'Some Engine']) {
    const [cookie] = await callOn(bus, 'org.gnome.SessionManager', '/org/gnome/SessionManager', 'org.gnome.SessionManager',
        'Inhibit', new GLib.Variant('(susu)', [app, 0, 'why', 8]), '(u)');
    check(`rule: ${app}'s in the background: counts`, await until(() => rule.inhibited), rule.describe());
    await callOn(bus, 'org.gnome.SessionManager', '/org/gnome/SessionManager', 'org.gnome.SessionManager', 'Uninhibit',
        new GLib.Variant('(u)', [cookie]), null);
    await until(() => !rule.inhibited);
}
// a suspend inhibitor alone is not one for idle
const [sus] = await callOn(bus, 'org.gnome.SessionManager', '/org/gnome/SessionManager', 'org.gnome.SessionManager',
    'Inhibit', new GLib.Variant('(susu)', ['vibeos.Navi', 0, 'route', 4]), '(u)');
check('rule: a suspend inhibitor alone: not for the screen', await stays(() => !rule.inhibited), rule.describe());
await callOn(bus, 'org.gnome.SessionManager', '/org/gnome/SessionManager', 'org.gnome.SessionManager', 'Uninhibit',
    new GLib.Variant('(u)', [sus]), null);
check('rule: told each change', changes >= 8, `${changes}`);
rule.destroy();

print(failures ? `FAILED ${failures}` : 'ALL PASSED');
System.exit(failures ? 1 : 0);
