// The idle inhibitor rule (idleinhibit.js) in a headless GNOME Shell of the test's own (idle-inhibit-shell.sh runs this
// as the shell's automation script), with real windows: GTK 4 apps of the test's (idle-inhibit-app.js), maximized as
// on a phone, started with desktop files of their own, so the shell's window tracker knows them, and gnome-session a
// stand-in on the shell's bus (as idle-inhibit.js's).
//
//   S  org.freedesktop.ScreenSaver is the shell's (its owner's PID is the shell's), GetActive not supported
//   G  a game (vibeos.RigGame) holding org.freedesktop.ScreenSaver's Inhibit, as a game engine does: forwarded in its
//      app's name (its PID's window), the screen kept on while it is in front; another app in front: ignored; home
//      (every window minimized): ignored; in front again: counts; the game quits: let go
//   V  the Video Player's calls, made by a stand-in of the test's with its app id (vibeos.Video: GTK's idle inhibitor
//      while a film plays, its MPRIS player, apps/video/main.c). GTK 4 on Wayland holds an idle inhibitor as a Wayland
//      one (zwp_idle_inhibitor_v1), not through gnome-session: mutter asks org.freedesktop.ScreenSaver, now the
//      shell's, as "mutter" (no app), while the window is not covered (meta-wayland-idle-inhibit.c: not "effectively
//      obscured"), and that counts as before. A film in front: the screen stays on; another app over it: mutter lets
//      go; as the Video Player has it behind another app, sound and no idle inhibitor: nothing keeps the screen on,
//      and it goes on playing
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Shell from 'gi://Shell';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

const DIR = GLib.path_get_dirname(GLib.filename_from_uri(import.meta.url)[0]);
const EMULATED = !!GLib.getenv('VIBEOS_TEST_EMULATED');
let failures = 0;
const say = (...a) => print('TEST', ...a);
function check(name, ok, detail = '') {
    say(ok ? 'PASS' : 'FAIL', name, ok ? '' : detail);
    if (!ok)
        failures++;
}
const sleep = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms * (EMULATED ? 4 : 1), () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));
async function until(cond, ms = 5000) {
    const end = Date.now() + ms * (EMULATED ? 4 : 1);
    while (Date.now() < end) {
        if (cond())
            return true;
        await sleep(50);
    }
    return cond();
}
const bus = Gio.DBus.session;
function call(name, path, iface, method, params, type) {
    return new Promise((resolve, reject) => bus.call(name, path, iface, method, params,
        type ? new GLib.VariantType(type) : null, Gio.DBusCallFlags.NONE, EMULATED ? 30000 : 5000, null, (o, res) => {
            try {
                resolve(o.call_finish(res).deepUnpack());
            } catch (e) {
                reject(e);
            }
        }));
}

// ---- gnome-session, a stand-in (its Inhibit, Uninhibit, GetInhibitors and Inhibitor objects) -----------------------
const SM_XML = `<node><interface name="org.gnome.SessionManager">
  <method name="Inhibit"><arg type="s" direction="in"/><arg type="u" direction="in"/><arg type="s" direction="in"/>
    <arg type="u" direction="in"/><arg type="u" direction="out"/></method>
  <method name="Uninhibit"><arg type="u" direction="in"/></method>
  <method name="IsInhibited"><arg type="u" direction="in"/><arg type="b" direction="out"/></method>
  <method name="GetInhibitors"><arg type="ao" direction="out"/></method>
  <method name="RegisterClient"><arg type="s" direction="in"/><arg type="s" direction="in"/>
    <arg type="o" direction="out"/></method>
  <signal name="InhibitorAdded"><arg type="o"/></signal><signal name="InhibitorRemoved"><arg type="o"/></signal>
</interface></node>`;
const INHIBITOR_XML = `<node><interface name="org.gnome.SessionManager.Inhibitor">
  <method name="GetAppId"><arg type="s" direction="out"/></method>
  <method name="GetFlags"><arg type="u" direction="out"/></method>
</interface></node>`;
const session = {next: 0, inhibitors: new Map()};
const smObject = Gio.DBusExportedObject.wrapJSObject(SM_XML, {
    InhibitAsync([app, , reason, flags], invocation) {
        const cookie = ++session.next;
        const path = `/org/gnome/SessionManager/Inhibitor${cookie}`;
        const object = Gio.DBusExportedObject.wrapJSObject(INHIBITOR_XML, {GetAppId: () => app, GetFlags: () => flags});
        object.export(bus, path);
        const sender = invocation.get_sender();
        // gnome-session lets an inhibitor go when its caller leaves the bus
        const watch = Gio.bus_watch_name_on_connection(bus, sender, Gio.BusNameWatcherFlags.NONE, null,
            () => release(cookie));
        session.inhibitors.set(cookie, {app, flags, reason, path, object, watch});
        invocation.return_value(new GLib.Variant('(u)', [cookie]));
        smObject.emit_signal('InhibitorAdded', new GLib.Variant('(o)', [path]));
    },
    UninhibitAsync([cookie], invocation) {
        release(cookie);
        invocation.return_value(null);
    },
    IsInhibited: flags => [...session.inhibitors.values()].some(i => i.flags & flags),
    GetInhibitors: () => [...session.inhibitors.values()].map(i => i.path),
    // GTK registers each app as a client before it inhibits through gnome-session
    RegisterClient: () => `/org/gnome/SessionManager/Client${++session.next}`,
});
function release(cookie) {
    const i = session.inhibitors.get(cookie);
    if (!i)
        return;
    session.inhibitors.delete(cookie);
    Gio.bus_unwatch_name(i.watch);
    i.object.unexport();
    smObject.emit_signal('InhibitorRemoved', new GLib.Variant('(o)', [i.path]));
}
const held = () => [...session.inhibitors.values()];
const apps = () => held().map(i => i.app).sort().join(',');

// ---- the apps ---------------------------------------------------------------------------------------------------
const procs = [];
const rig = method => call('vibeos.Video', '/vibeos/Rig', 'vibeos.Rig', method, null, null);
function start(...args) {
    const proc = Gio.Subprocess.new(['gjs', '-m', `${DIR}/idle-inhibit-app.js`, ...args], Gio.SubprocessFlags.NONE);
    procs.push(proc);
    return proc;
}
const appWindow = id => global.get_window_actors().map(a => a.meta_window)
    .find(w => Shell.WindowTracker.get_default().get_window_app(w)?.get_id() === `${id}.desktop`) ?? null;
function front(win) {
    win.unminimize();
    Main.activateWindow(win);
}
function home() {
    for (const a of global.get_window_actors())
        a.meta_window.minimize();
}
const focusedApp = () => {
    const w = global.display.focus_window;
    return w ? Shell.WindowTracker.get_default().get_window_app(w)?.get_id() ?? w.get_wm_class() : 'none';
};

export const METRICS = {};

export async function run() {
    await sleep(1000);
    Main.overview.hide();
    await until(() => !Main.overview.visible, 10000);
    smObject.export(bus, '/org/gnome/SessionManager');
    await new Promise(resolve => Gio.bus_own_name_on_connection(bus, 'org.gnome.SessionManager',
        Gio.BusNameOwnerFlags.NONE, () => resolve(), null));
    const m = await import(`file://${DIR}/ext/idleinhibit.js`);

    // S
    m.serveScreenSaver();
    await sleep(300);
    const [owner] = await call('org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus', 'GetNameOwner',
        new GLib.Variant('(s)', ['org.freedesktop.ScreenSaver']), '(s)');
    const [ownerPid] = await call('org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus',
        'GetConnectionUnixProcessID', new GLib.Variant('(s)', [owner]), '(u)');
    const shellPid = new Gio.Credentials().get_unix_pid();
    check('S org.freedesktop.ScreenSaver is the shell\'s', ownerPid === shellPid, `${ownerPid} vs ${shellPid}`);
    let unsupported = false;
    try {
        await call('org.freedesktop.ScreenSaver', '/org/freedesktop/ScreenSaver', 'org.freedesktop.ScreenSaver',
            'GetActive', null, '(b)');
    } catch (e) {
        unsupported = /NotSupported/.test(e.message);
    }
    check('S GetActive: not supported, as GNOME\'s proxy', unsupported);
    const rule = new m.IdleInhibitors();
    const why = () => `inhibited ${rule.inhibited}; ${rule.describe()}; focus ${focusedApp()}; held ${apps()}`;

    // G
    const notes = start('notes');
    await until(() => appWindow('vibeos.RigNotes'), 15000);
    const game = start('game');
    await until(() => appWindow('vibeos.RigGame'), 15000);
    const gameWin = appWindow('vibeos.RigGame'), notesWin = appWindow('vibeos.RigNotes');
    check('G both apps\' windows, known by their apps', !!gameWin && !!notesWin, `${!!gameWin} ${!!notesWin}`);
    if (!gameWin || !notesWin) {
        finish();
        return;
    }
    front(gameWin);
    check('G the game in front holds org.freedesktop.ScreenSaver\'s Inhibit: forwarded in its app\'s name',
        await until(() => held().some(i => i.app === 'vibeos.RigGame' && i.flags === 8)), why());
    check('G ... and the screen stays on', await until(() => rule.inhibited), why());
    front(notesWin);
    check('G another app in front: the game\'s ignored', await until(() => !rule.inhibited), why());
    home();
    await sleep(500);
    check('G home: still ignored', !rule.inhibited, why());
    front(gameWin);
    check('G the game in front again: counts', await until(() => rule.inhibited), why());
    game.force_exit();
    check('G the game quits: its inhibitor let go', await until(() => !held().some(i => i.app === 'vibeos.RigGame')),
        why());
    check('G ... nothing keeps the screen on', await until(() => !rule.inhibited), why());

    // V
    start('video');
    await until(() => appWindow('vibeos.Video'), 15000);
    const videoWin = appWindow('vibeos.Video');
    check('V the video app\'s window', !!videoWin);
    if (videoWin) {
        const mutter = () => held().some(i => i.app === 'mutter');
        front(videoWin);
        check('V a film playing in front: GTK\'s idle inhibitor reaches gnome-session through the shell, as "mutter"',
            await until(mutter), why());
        check('V ... the screen stays on', await until(() => rule.inhibited), why());
        check('V ... not through gnome-session in the app\'s name', !held().some(i => i.app === 'vibeos.Video'), why());
        front(notesWin);
        check('V another app over it: mutter lets go, nothing keeps the screen on',
            await until(() => !mutter() && !rule.inhibited), why());
        front(videoWin);
        check('V in front again: held again', await until(() => mutter() && rule.inhibited), why());
        // what the Video Player does behind another app with sound: no idle inhibitor, the sound goes on
        await rig('Sound');
        front(notesWin);
        check('V sound behind another app (the Video Player\'s way): nothing keeps the screen on',
            await until(() => !mutter() && !rule.inhibited), why());
        front(videoWin);
        await sleep(1000);
        check('V ... nor with it in front again, its inhibitor let go', !mutter() && !rule.inhibited, why());
        const [status] = await call('org.mpris.MediaPlayer2.vibeos.Video', '/org/mpris/MediaPlayer2',
            'org.freedesktop.DBus.Properties', 'Get', new GLib.Variant('(ss)', ['org.mpris.MediaPlayer2.Player',
                'PlaybackStatus']), '(v)');
        check('V ... and it goes on playing', status.unpack() === 'Playing', status.unpack());
    }
    rule.destroy();
    finish();
}

function finish() {
    for (const p of procs)
        p.force_exit();
    say(failures ? `${failures} FAILED` : 'ALL PASSED');
}
