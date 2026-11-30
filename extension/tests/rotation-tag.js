// A window's own orientation, on copies of rotation.js with stand-ins for GNOME Shell (rotation-tag.sh):
//
//   tag      a window tagged "vibeos-orientation:landscape" holds the panel sideways while it is in front, and
//            ":portrait" upright, whatever its app's desktop file says; a tag set or changed while it is in front is
//            followed at once (notify::tag), on windows there when the rule began and on ones made after
//   turn     a tag holds only until the phone's next turn: then the panel turns the way the phone is held, follows
//            it, and that tag is spent (a restack does not bring it back) until the window sets one again; the
//            full-screen button, out with the button, a turn: landscape again
//   other    any other tag, or none, leaves it to X-Phone-Orientation, and without that the panel follows the phone
//   off      destroyed, the rule hears no window and watches no turn
//   sensor   the turn watch on a stand-in iio-sensor-proxy: the accelerometer claimed on a connection of its own (not
//            the shell's), the reading once claimed the way the phone is held, "undefined" (flat) no turn, the first
//            other way the turn with its transform, once; stopped, the claim goes with its connection
//   old      a mutter without tags: no window is watched, a tag is not read, the desktop file decides
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import System from 'system';

import {Emitter, Win, app} from './rotation-tag-stand-ins.js';

let failures = 0;
function check(name, ok, detail = '') {
    print(ok ? 'PASS' : 'FAIL', name, detail);
    if (!ok)
        failures++;
}

// the phone's one workspace: the windows over the launcher, the last in front
const windows = [];
const display = new Emitter();
display.list_all_windows = () => [...windows];
display.sort_windows_by_stacking = list => [...list];
globalThis.global = {
    display,
    window_manager: new Emitter(),
    workspace_manager: {get_active_workspace: () => ({list_windows: () => [...windows]})},
};

function open(win) {
    windows.push(win);
    display.emit('window-created', win);
    display.emit('restacked');
    return win;
}

const settle = () => {
    while (GLib.MainContext.default().iteration(false))
        ;
};

// a rule following the phone, its holds recorded instead of the panel turned
function rotation(Rotation) {
    const r = Object.create(Rotation.prototype);
    Object.assign(r, {
        _sensor: new Emitter(), _tracker: null, _keyguard: null, _home: null, _held: false, _syncId: 0,
        _settleId: 0, _starting: null, _startingId: 0, _destroyedAt: 0, _forced: false, _resyncId: 0,
        _waits: new Map(), _spent: new WeakMap(), _turns: null, _followTo: null, holds: [], watches: [],
    });
    // the phone's turns, as the test makes them: turn(transform) on the watch running
    r._watchTurn = onTurn => {
        const watch = {onTurn, stopped: false, stop() {
            this.stopped = true;
        }};
        r.watches.push(watch);
        return watch;
    };
    r.turn = transform => {
        const watch = r.watches.at(-1);
        if (watch && !watch.stopped)
            watch.onTurn(transform);
        settle();
    };
    r.watching = () => r.watches.filter(w => !w.stopped).length;
    r._tracker = {get_window_app: win => win?.app ?? null};
    for (const [method, name] of [['hold', 'upright'], ['holdHome', 'home'], ['holdPortrait', 'portrait'],
        ['holdSideways', 'sideways'], ['release', 'follow']])
        r[method] = () => r.holds.push(name);
    const keyguard = new Emitter();
    keyguard.showing = false;
    r.follow(keyguard, {isHome: () => false});
    settle();
    return r;
}

const last = r => r.holds.at(-1);

// ---- a mutter with tags ---------------------------------------------------------------------------------------
const {Rotation} = await import('./rotation-tags.js');
const before = open(new Win('YouTube (there before)', app()));
const r = rotation(Rotation);
check('other: an untagged window of an app with no orientation follows the phone', last(r) === 'follow',
    r.holds.join(','));
before.setTag('vibeos-orientation:landscape');
settle();
check('tag: landscape set on a window there before the rule holds the panel sideways at once', last(r) === 'sideways',
    r.holds.join(','));
before.setTag('vibeos-orientation:portrait');
settle();
check('tag: portrait after it holds it upright', last(r) === 'portrait', r.holds.join(','));

const game = open(new Win('a game', app('portrait')));
settle();
check('other: an untagged window in front: its desktop file (portrait)', last(r) === 'portrait', r.holds.join(','));
game.setTag('vibeos-orientation:landscape');
settle();
check('tag: a tag on a window made after the rule began is followed, over its desktop file',
    last(r) === 'sideways', r.holds.join(','));
game.setTag('com.example.something-else');
settle();
check('other: another tag leaves it to the desktop file', last(r) === 'portrait', r.holds.join(','));
game.setTag('vibeos-orientation:upside-down');
settle();
check('other: an orientation it does not know too', last(r) === 'portrait', r.holds.join(','));

const mail = open(new Win('mail', app()));
settle();
check('other: an untagged window of an app with none in front: follows the phone', last(r) === 'follow',
    r.holds.join(','));
const n = r.holds.length;
game.setTag('vibeos-orientation:landscape');
settle();
check('tag: a tag on a window behind changes nothing', last(r) === 'follow', r.holds.slice(n).join(','));

// ---- a turn of the phone ends a tag -------------------------------------------------------------------------
windows.length = 0;
const yt = open(new Win('YouTube', app()));
settle();
check('turn: no tag, no turn watched', r.watching() === 0, `${r.watching()}`);
yt.setTag('vibeos-orientation:landscape');         // the full-screen button, the phone upright
settle();
check('turn: the full-screen button holds sideways, a turn watched', last(r) === 'sideways' && r.watching() === 1,
    `${r.holds.join(',')}; ${r.watching()}`);
const watches = r.watches.length;
display.emit('restacked');
settle();
check('turn: a restack keeps the one watch', r.watches.length === watches && r.watching() === 1,
    `${r.watches.length - watches} more`);
yt.setTag('vibeos-orientation:portrait');          // out with the button: upright, a new watch from here
settle();
check('turn: out with the button holds upright, the watch begun again', last(r) === 'portrait' &&
    r.watching() === 1 && r.watches.at(-2).stopped, `${r.holds.join(',')}; ${r.watching()}`);
r.turn(1);                                          // the phone turned sideways
check('turn: a turn ends the tag: the panel turns the way the phone is held and follows it',
    last(r) === 'follow' && r._followTo === 1 && r.watching() === 0,
    `${r.holds.join(',')}; to ${r._followTo}; ${r.watching()}`);
r._followTo = null;                                 // what _converge does with it
display.emit('restacked');
settle();
check('turn: the spent tag stays spent (a restack, the same tag)', last(r) === 'follow' && r.watching() === 0,
    r.holds.join(','));
yt.setTag('');                                      // the composer saw the panel turn against it: cleared
settle();
yt.setTag('vibeos-orientation:portrait');          // the app asks for portrait again: honoured again
settle();
check('turn: the tag set again holds again', last(r) === 'portrait' && r.watching() === 1, r.holds.join(','));
yt.setTag('vibeos-orientation:landscape');
settle();
r.turn(3);
check('turn: the landscape tag ends at a turn too', last(r) === 'follow' && r._followTo === 3, r.holds.join(','));
r._followTo = null;
yt.setTag('vibeos-orientation:landscape');         // the same string again: no notify, mutter's as it is
settle();
check('turn: the same tag again is no new request', last(r) === 'follow' && r.watching() === 0, r.holds.join(','));
yt.setTag('vibeos-orientation:portrait');
settle();
const mail2 = open(new Win('mail again', app()));
settle();
check('turn: another app in front: no turn watched', r.watching() === 0 && last(r) === 'follow', r.holds.join(','));
windows.splice(windows.indexOf(mail2), 1);
display.emit('restacked');
settle();
check('turn: back to the tagged window: held again, a turn watched from here', last(r) === 'portrait' &&
    r.watching() === 1, r.holds.join(','));

r.destroy();
check('off: no window is heard after destroy, no turn watched', windows.every(w => !w.heard('notify::tag', r)) &&
    !display.heard('window-created', r) && r.watching() === 0);

// ---- a mutter without tags ------------------------------------------------------------------------------------
windows.length = 0;
const old = await import('./rotation-old.js');
const tagged = open(new Win('YouTube', app()));
tagged.tag = 'vibeos-orientation:landscape';
const o = rotation(old.Rotation);
check('old: no window watched', !tagged.heard('notify::tag', o) && !display.heard('window-created', o));
check('old: a tag is not read: the app has no orientation, the panel follows the phone', last(o) === 'follow',
    o.holds.join(','));
const oldGame = open(new Win('a game', app('landscape')));
oldGame.tag = 'vibeos-orientation:portrait';
display.emit('restacked');
settle();
check('old: the desktop file decides', last(o) === 'sideways', o.holds.join(','));
check('old: no turn watched', o.watching() === 0 && o.watches.length === 0);
o.destroy();

// ---- the turn watch against a stand-in iio-sensor-proxy --------------------------------------------------------
const SENSOR_XML = `<node><interface name="net.hadess.SensorProxy">
  <method name="ClaimAccelerometer"/><method name="ReleaseAccelerometer"/>
  <property name="HasAccelerometer" type="b" access="read"/>
  <property name="AccelerometerOrientation" type="s" access="read"/>
</interface></node>`;
const proxyBus = Gio.DBus.system;               // the test's bus (dbus-run-session's, as the system bus)
const sensor = {reading: 'normal', claims: [], releases: [], vanished: [], watches: new Map()};
// who claims: the caller of each claim, and when its name goes
let claimedNow = null;
const claimed = new Promise(resolve => {
    claimedNow = resolve;
});
const iface = Gio.DBusExportedObject.wrapJSObject(SENSOR_XML, {
    ClaimAccelerometerAsync(_params, invocation) {
        const sender = invocation.get_sender();
        sensor.claims.push(sender);
        sensor.watches.set(sender, Gio.bus_watch_name_on_connection(proxyBus, sender, Gio.BusNameWatcherFlags.NONE,
            null, () => sensor.vanished.push(sender)));
        invocation.return_value(null);
        claimedNow();
    },
    ReleaseAccelerometerAsync(_params, invocation) {
        sensor.releases.push(invocation.get_sender());
        invocation.return_value(null);
    },
    get HasAccelerometer() {
        return true;
    },
    get AccelerometerOrientation() {
        return sensor.reading;
    },
});
iface.export(proxyBus, '/net/hadess/SensorProxy');
const owned = new Promise(resolve => Gio.bus_own_name_on_connection(proxyBus, 'net.hadess.SensorProxy',
    Gio.BusNameOwnerFlags.NONE, () => resolve(), null));
await owned;
function setReading(reading) {
    sensor.reading = reading;
    iface.emit_property_changed('AccelerometerOrientation', new GLib.Variant('s', reading));
    iface.flush();
}
async function spin(ms) {
    await new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
        resolve();
        return GLib.SOURCE_REMOVE;
    }));
}

const turns = [];
const watch = Rotation.prototype._watchTurn.call(null, transform => turns.push(transform));
await claimed;
await spin(200);
check('sensor: the accelerometer claimed on a connection of its own, not the shell\'s',
    sensor.claims.length === 1 && sensor.claims[0] !== proxyBus.get_unique_name(), sensor.claims.join(','));
setReading('undefined');                         // lying flat: no way of its own
await spin(150);
check('sensor: the reading once claimed is the way the phone is held, flat is no turn', turns.length === 0,
    turns.join(','));
setReading('normal');
await spin(150);
check('sensor: back to that way is no turn', turns.length === 0, turns.join(','));
setReading('left-up');
await spin(150);
check('sensor: turned: once, with its transform (left-up: 1)', turns.length === 1 && turns[0] === 1, turns.join(','));
setReading('right-up');
await spin(150);
check('sensor: once only', turns.length === 1, turns.join(','));
watch.stop();
await spin(300);
check('sensor: stopped, the claim goes with its connection', sensor.vanished.includes(sensor.claims[0]),
    sensor.vanished.join(','));

const early = Rotation.prototype._watchTurn.call(null, transform => turns.push(transform));
early.stop();                                     // stopped before it opened
await spin(300);
setReading('normal');
await spin(150);
check('sensor: a watch stopped at once never calls', turns.length === 1, turns.join(','));

print(failures ? `FAILED ${failures}` : 'ALL PASSED');
System.exit(failures ? 1 : 0);
