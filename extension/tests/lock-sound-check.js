// lock-sound-check.js (run by lock-sound.sh): locksound.js and units.js's deviceIsTablet() without a sound card, a
// shell or a device.
//
//   files     the lock and unlock sounds found in vibeos-sounds' ui/ of made-up data dirs (the first that has one),
//             none where it is not installed; what libcanberra is handed: the file, an event sound, cached, at -6 dB.
//   silence   a phone, the switch off, Vibrate, Mute, Do Not Disturb, a call, a muted output, one at zero and no output
//             each keep it silent; a tablet with none of them plays.
//   tablet    deviceIsTablet(): the built-in panel's smallest width by units.js's rule (VIBEOS_DENSITY too), whichever
//             monitor is primary: a tablet, a phone, a phone docked to a TV (a phone), a desktop with no built-in
//             panel and a panel that is off (the primary monitor's rule).
//   keyguard  LockSounds on a stand-in keyguard, the real vibeos.Shell schema (memory backend) and stand-ins for
//             feedbackd's and GNOME's notification schemas: nothing for the lock the session starts in; nothing for
//             waking to the lock screen or going dark over it; one lock sound per lock and one unlock sound per unlock,
//             sent after the lock or unlock has returned; the unlock with the screen off is silent; an unlock right
//             after a lock stops the lock's sound; a phone, the switch, Do Not Disturb, feedbackd's modes, a call and
//             a muted output keep it silent and the switch is read live; nothing goes into the server's cache;
//             destroy lets go of the keyguard.
import GLib from 'gi://GLib';
import Gio from 'gi://Gio';
import System from 'system';

import {LOCK, LOCK_SOUND_DB, LOCK_SOUNDS_KEY, LockSounds, UNLOCK, lockSilence, lockSoundAttrs, lockSoundFile}
    from './locksound.js';

// units.js reads the primary monitor as it loads: here there is none (its fallback, a phone's size: TABLET false)
globalThis.global = {display: {get_primary_monitor: () => -1}};
const {TABLET, deviceIsTablet, smallestWidthDp} = await import('./units.js');

let failures = 0;
function check(name, ok, detail = '') {
    print(ok ? 'PASS' : 'FAIL', name, ok ? '' : detail);
    if (!ok)
        failures++;
}

const sleep = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));

// ---- files ----------------------------------------------------------------------------------------------------------

const root = GLib.dir_make_tmp('lock-sound-XXXXXX');
function put(path) {
    const full = `${root}/${path}`;
    GLib.mkdir_with_parents(GLib.path_get_dirname(full), 0o755);
    GLib.file_set_contents(full, 'not really a sound');
    return full;
}
const lockFile = put('second/sounds/vibeos/ui/Lock.ogg');
const unlockFile = put('second/sounds/vibeos/ui/Unlock.ogg');
const firstUnlock = put('first/sounds/vibeos/ui/Unlock.ogg');
const dirs = [`${root}/first`, `${root}/second`];
const empty = `${root}/empty`;
GLib.mkdir_with_parents(empty, 0o755);

check('files: the lock sound, from the dir that has it', lockSoundFile(LOCK, dirs) === lockFile,
    lockSoundFile(LOCK, dirs));
check('files: the unlock sound, from the first dir that has it', lockSoundFile(UNLOCK, dirs) === firstUnlock,
    lockSoundFile(UNLOCK, dirs));
check('files: none where vibeos-sounds is not installed', lockSoundFile(LOCK, [empty]) === null);
const attrs = lockSoundAttrs(LOCK, lockFile);
check('files: libcanberra gets the file, as an event sound, 6 dB down, never from the cache (which plays at full)',
    attrs['media.filename'] === lockFile && attrs['media.role'] === 'event' &&
    attrs['canberra.cache-control'] === 'never' && attrs['canberra.volume'] === '-6' && LOCK_SOUND_DB === -6 &&
    attrs['event.id'] !== lockSoundAttrs(UNLOCK, unlockFile)['event.id'], JSON.stringify(attrs));

// ---- silence --------------------------------------------------------------------------------------------------------

const out = {is_muted: false, volume: 40000};
const loud = {tablet: true, enabled: true, profile: 'full', dnd: false, inCall: false, streams: [out]};
check('silence: a tablet with nothing against it plays', lockSilence(loud) === null, lockSilence(loud));
for (const [name, change, want] of [
    ['a phone', {tablet: false}, 'not a tablet'],
    ['the switch off', {enabled: false}, 'switched off'],
    ['Vibrate', {profile: 'quiet'}, 'profile quiet'],
    ['Mute', {profile: 'silent'}, 'profile silent'],
    ['Do Not Disturb', {dnd: true}, null],
    ['a call', {inCall: true}, null],
    ['a muted output', {streams: [{is_muted: true, volume: 40000}]}, 'muted'],
    ['an output at zero', {streams: [out, {is_muted: false, volume: 0}]}, 'volume 0'],
    ['no output', {streams: [null]}, 'no stream'],
]) {
    const why = lockSilence({...loud, ...change});
    check(`silence: ${name}`, why !== null && (want === null || why === want), `${why}`);
}

// ---- tablet ---------------------------------------------------------------------------------------------------------

// mutter's monitors as deviceIsTablet() reads them: the monitor manager's MetaMonitors and the display's geometry
function screens(list, primary = 0) {
    const monitors = list.map(([connector, builtin]) => ({
        is_builtin: () => builtin,
        get_connector: () => connector,
    }));
    return {
        monitors: {
            get_monitors: () => monitors,
            get_monitor_for_connector: c => list.findIndex(([connector, , , on]) => connector === c && on !== false),
        },
        display: {
            get_primary_monitor: () => primary,
            get_monitor_geometry: i => ({x: 0, y: 0, width: list[i][2].w, height: list[i][2].h}),
            get_monitor_scale: i => list[i][2].scale,
        },
    };
}
const tabletPanel = ['DSI-1', true, {w: 1280, h: 800, scale: 2}];      // 1600 x 2560 px at 2: 800 dp
const phonePanel = ['DSI-1', true, {w: 360, h: 760, scale: 3}];        // 1080 x 2280 px at 3: 360 dp
const tv = ['HDMI-A-1', false, {w: 1920, h: 1080, scale: 1}];          // 1080 dp: a tablet's size
check('tablet: with no monitor read, units.js\'s own fallback is not a tablet', TABLET === false);
let s = screens([tabletPanel]);
check('tablet: a tablet\'s panel', deviceIsTablet(s.display, s.monitors) === true);
s = screens([phonePanel]);
check('tablet: a phone\'s panel', deviceIsTablet(s.display, s.monitors) === false);
s = screens([phonePanel, tv], 1);
check('tablet: a phone docked to a TV, the TV primary, is a phone', deviceIsTablet(s.display, s.monitors) === false);
s = screens([tv, ['DSI-1', true, {w: 360, h: 760, scale: 3}, false]], 0);
check('tablet: a panel that is off: the primary monitor\'s rule (TABLET, false here as nothing was read)',
    deviceIsTablet(s.display, s.monitors) === false);
s = screens([tv]);
check('tablet: no built-in panel: the primary monitor\'s rule', deviceIsTablet(s.display, s.monitors) === false);
check('tablet: no monitor manager: the primary monitor\'s rule', deviceIsTablet(s.display, null) === false);
check('tablet: smallest width as units.js reads it', smallestWidthDp(1280, 800, 2) === 800 &&
    smallestWidthDp(360, 760, 3) === 360, `${smallestWidthDp(1280, 800, 2)} ${smallestWidthDp(360, 760, 3)}`);
GLib.setenv('VIBEOS_DENSITY', '2', true);
check('tablet: VIBEOS_DENSITY counts: 1080 px at density 2 is 540 dp', smallestWidthDp(360, 760, 3) === 540,
    `${smallestWidthDp(360, 760, 3)}`);
// 600 dp exactly is a tablet, 599 is not
GLib.setenv('VIBEOS_DENSITY', '3', true);
check('tablet: 600 dp is a tablet, 599 dp is not',
    deviceIsTablet(...(x => [x.display, x.monitors])(screens([['DSI-1', true, {w: 600, h: 960, scale: 3}]])))
    === true &&
    deviceIsTablet(...(x => [x.display, x.monitors])(screens([['DSI-1', true, {w: 599, h: 960, scale: 3}]])))
    === false);
GLib.unsetenv('VIBEOS_DENSITY');

// ---- keyguard -------------------------------------------------------------------------------------------------------

// keyguard.js's Keyguard as LockSounds sees it: showing, and 'changed' (emitted for more than a lock or an unlock)
class StandInKeyguard {
    constructor() {
        this.showing = false;
        this._handlers = new Map();
        this._next = 1;
    }

    connect(signal, callback) {
        const id = this._next++;
        this._handlers.set(id, {signal, callback});
        return id;
    }

    disconnect(id) {
        this._handlers.delete(id);
    }

    get connections() {
        return this._handlers.size;
    }

    set(showing) {
        this.showing = showing;
        for (const {signal, callback} of [...this._handlers.values()]) {
            if (signal === 'changed')
                callback();
        }
    }
}

// sounds.js's Player as LockSounds uses it: each play is kept, and ends when the test says or when it is cancelled
class StandInPlayer {
    constructor() {
        this.plays = [];
        this.preloads = [];
    }

    load() {
        return Promise.resolve(true);
    }

    preload(a) {
        this.preloads.push(a);
        return true;
    }

    play(a, done, cancellable) {
        const play = {attrs: a, done, cancellable, ended: false};
        this.plays.push(play);
        // (GJS's Gio.Cancellable.connect is g_cancellable_connect: the callback alone)
        cancellable?.connect(() => {
            if (!play.ended) {
                play.ended = true;
                play.cancelled = true;
                done(new Gio.IOErrorEnum({code: Gio.IOErrorEnum.CANCELLED, message: 'cancelled'}));
            }
        });
        return true;
    }

    finish() {
        for (const play of this.plays) {
            if (!play.ended) {
                play.ended = true;
                play.done(null);
            }
        }
    }
}

const shell = new Gio.Settings({schema_id: 'vibeos.Shell'});
const notifications = new Gio.Settings({schema_id: 'org.gnome.desktop.notifications'});
const feedbackd = new Gio.Settings({schema_id: 'org.sigxcpu.feedbackd'});
check('keyguard: the switch is on by default', shell.get_boolean(LOCK_SOUNDS_KEY) === true);

function setup({tablet = true, interactive = true} = {}) {
    const keyguard = new StandInKeyguard();
    const player = new StandInPlayer();
    const state = {tablet, interactive, inCall: false, streams: [{is_muted: false, volume: 40000}]};
    const log = [];
    const sounds = {
        player,
        get inCall() {
            return state.inCall;
        },
        streams: () => state.streams,
    };
    const lock = new LockSounds({keyguard, sounds, settings: shell, notifications, feedbackd,
        tablet: () => state.tablet, interactive: () => state.interactive, dirs, log: line => log.push(line)});
    return {keyguard, player, state, log, lock};
}
const what = play => play.attrs['event.id'];
const idle = () => sleep(30);

{
    // the extension's order: LockSounds made, the startup lock, then started()
    const {keyguard, player, log, lock} = setup();
    keyguard.set(true);
    lock.started();
    await idle();
    check('keyguard: the lock the session starts in is silent', player.plays.length === 0, log.join(' | '));
    check('keyguard: nothing goes into the server\'s cache (a cached sample would play at full)',
        player.preloads.length === 0, JSON.stringify(player.preloads));
    // the screen waking to the lock screen, the clock ticking on it, the screen going off over it: 'changed', still
    // showing
    keyguard.set(true);
    keyguard.set(true);
    await idle();
    check('keyguard: waking to the lock screen is silent', player.plays.length === 0, log.join(' | '));

    keyguard.set(false);
    check('keyguard: the unlock returns before its sound is sent', player.plays.length === 0);
    await idle();
    check('keyguard: the first unlock after the start sounds once, the unlock sound',
        player.plays.length === 1 && what(player.plays[0]) === 'vibeos-unlock' &&
        player.plays[0].attrs['media.filename'] === firstUnlock && player.plays[0].attrs['canberra.volume'] === '-6',
        JSON.stringify(player.plays.map(p => p.attrs)));
    keyguard.set(false);
    await idle();
    check('keyguard: a change while unlocked plays nothing more', player.plays.length === 1);
    player.finish();

    keyguard.set(true);
    check('keyguard: the lock returns before its sound is sent', player.plays.length === 1);
    await idle();
    check('keyguard: a lock sounds once, the lock sound',
        player.plays.length === 2 && what(player.plays[1]) === 'vibeos-lock' &&
        player.plays[1].attrs['media.filename'] === lockFile, JSON.stringify(player.plays.map(p => p.attrs)));
    // unlocked while the lock sound still plays: it stops, the unlock sound starts
    keyguard.set(false);
    await idle();
    check('keyguard: an unlock right after a lock stops the lock\'s sound and plays its own',
        player.plays.length === 3 && player.plays[1].cancelled === true && what(player.plays[2]) === 'vibeos-unlock',
        JSON.stringify(player.plays.map(p => [what(p), !!p.cancelled])));
    check('keyguard: a stopped sound is logged as stopped',
        log.some(l => l.startsWith('lock') && l.includes('stopped')), log.join(' | '));
    player.finish();

    // a lock and an unlock in one go (before the main loop runs): the lock's sound is never sent
    keyguard.set(true);
    keyguard.set(false);
    await idle();
    check('keyguard: a lock taken back before its sound was sent sends only the unlock\'s',
        player.plays.length === 4 && what(player.plays[3]) === 'vibeos-unlock',
        JSON.stringify(player.plays.map(what)));
    player.finish();

    lock.destroy();
    check('keyguard: destroy lets go of the keyguard', keyguard.connections === 0);
    keyguard.set(true);
    await idle();
    check('keyguard: nothing after destroy', player.plays.length === 4);
}

{
    // the screen off as the keyguard goes (an unlock with no one looking: Android's mDeviceInteractive)
    const {keyguard, player, state, log, lock} = setup();
    keyguard.set(true);
    lock.started();
    state.interactive = false;
    keyguard.set(false);
    await idle();
    check('keyguard: an unlock with the screen off is silent', player.plays.length === 0 &&
        log.some(l => l.includes('silent (screen off)')), log.join(' | '));
    keyguard.set(true);
    await idle();
    check('keyguard: a lock with the screen going off sounds', player.plays.length === 1 &&
        what(player.plays[0]) === 'vibeos-lock', log.join(' | '));
    lock.destroy();
}

{
    // a phone: no cache, no sound
    const {keyguard, player, log, lock} = setup({tablet: false});
    keyguard.set(true);
    lock.started();
    await idle();
    keyguard.set(false);
    keyguard.set(true);
    await idle();
    check('keyguard: a phone plays nothing', player.plays.length === 0 &&
        log.every(l => l.includes('silent (not a tablet)')), log.join(' | '));
    lock.destroy();
}

{
    // the rules, read at each lock and unlock
    const {keyguard, player, state, log, lock} = setup();
    keyguard.set(true);
    lock.started();
    const cycle = async () => {
        const n = player.plays.length;
        keyguard.set(false);
        await idle();
        player.finish();
        keyguard.set(true);
        await idle();
        player.finish();
        return player.plays.length - n;
    };
    check('keyguard: unlocked and locked again: two sounds', await cycle() === 2, log.join(' | '));
    shell.set_boolean(LOCK_SOUNDS_KEY, false);
    check('keyguard: the switch off: none', await cycle() === 0 && log.at(-1).includes('switched off'),
        log.slice(-2).join(' | '));
    shell.reset(LOCK_SOUNDS_KEY);
    check('keyguard: the switch back on: two', await cycle() === 2);
    notifications.set_boolean('show-banners', false);
    check('keyguard: Do Not Disturb: none', await cycle() === 0, log.slice(-2).join(' | '));
    notifications.reset('show-banners');
    for (const profile of ['quiet', 'silent']) {
        feedbackd.set_string('profile', profile);
        // eslint-disable-next-line no-await-in-loop
        check(`keyguard: feedbackd's ${profile}: none`, await cycle() === 0, log.slice(-2).join(' | '));
    }
    feedbackd.reset('profile');
    state.inCall = true;
    check('keyguard: a call: none', await cycle() === 0, log.slice(-2).join(' | '));
    state.inCall = false;
    state.streams = [{is_muted: true, volume: 40000}];
    check('keyguard: a muted output: none', await cycle() === 0, log.slice(-2).join(' | '));
    state.streams = [{is_muted: false, volume: 40000}, {is_muted: false, volume: 0}];
    check('keyguard: the event stream at zero: none', await cycle() === 0, log.slice(-2).join(' | '));
    state.streams = [{is_muted: false, volume: 40000}];
    state.tablet = false;
    check('keyguard: a tablet that became a phone (a display-size change): none', await cycle() === 0);
    state.tablet = true;
    check('keyguard: and all clear again: two', await cycle() === 2);
    lock.destroy();
}

{
    // vibeos-sounds not installed: silent, said why
    const keyguard = new StandInKeyguard();
    const player = new StandInPlayer();
    const log = [];
    const sounds = {player, inCall: false, streams: () => [{is_muted: false, volume: 1}]};
    const lock = new LockSounds({keyguard, sounds, settings: shell, notifications, feedbackd, tablet: () => true,
        dirs: [empty], log: line => log.push(line)});
    keyguard.set(true);
    lock.started();
    keyguard.set(false);
    await idle();
    check('keyguard: vibeos-sounds not installed: silent', player.plays.length === 0 &&
        log.some(l => l.includes('silent (not installed)')), log.join(' | '));
    lock.destroy();
}

print(failures ? `${failures} failed` : 'all passed');
System.exit(failures ? 1 : 0);
