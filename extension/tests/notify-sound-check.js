// notify-sound-check.js (run by notify-sound.sh): notifysound.js without a sound card or a shell.
//
//   choice    soundFor/chosenSound in made-up data dirs: the default from vibeos-sounds' index (Argon), a file chosen
//             (a URI or a path), one that is not there (the default), None, 'default', no sound installed (the sound
//             theme's), an app's own file (as it is), a notification that asks for no sound; which theme names are a
//             notification's (the chosen sound) and which keep the theme's (a call's, an alarm's, a system event's).
//   quiet     Vibrate, Mute, Do Not Disturb, a call, an app's sounds off, low urgency, the app in front.
//   front     the app in front known by its desktop id, as the shell's Shell.Apps are: after a language change its
//             window's Shell.App is another object than its notifications' source's (appwindows.js), and a resident
//             one from it stays silent all the same; another app in front, or none, and it plays.
//   posted    NotifySound on a stand-in message tray (GObjects with GNOME's signals): a new notification and a replaced
//             one each play once, after the Notify; the key, feedbackd's profile and Do Not Disturb read live from the
//             real vibeos.Shell schema (memory backend); one taken away before it is looked at plays nothing; a source
//             added later is followed; destroy lets go of everything.
//   rings     a call and an alarm sound once: the Phone's incoming call and the Clock's ringing alarm, posted as their
//             notifiers post them (no sound asked for), play nothing beside the Phone's ring and the Clock's klaxon,
//             and while a call rings nothing else sounds; another app's call, alarm and system sounds keep the
//             theme's, None or not.
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
import Gio from 'gi://Gio';
import System from 'system';

import {
    chosenSound, defaultSound, isNotificationName, NONE, NOTIFICATION_KEY, NotifySound, quiet, soundFor,
} from './notifysound.js';

let failures = 0;
function check(name, ok, detail = '') {
    print(ok ? 'PASS' : 'FAIL', name, ok ? '' : detail);
    if (!ok)
        failures++;
}
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);

function sleep(ms) {
    return new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
        resolve();
        return GLib.SOURCE_REMOVE;
    }));
}

// ---- the data dirs --------------------------------------------------------------------------------------------------

const root = GLib.dir_make_tmp('notify-sound-XXXXXX');
function put(path, text = 'not really a sound') {
    const full = `${root}/${path}`;
    GLib.mkdir_with_parents(GLib.path_get_dirname(full), 0o755);
    GLib.file_set_contents(full, text);
    return full;
}
// "first" has vibeos-sounds with an index that names Tethys as the default; "second" has Argon and no index
const tethys = put('first/sounds/vibeos/notifications/Tethys.ogg');
put('first/sounds/vibeos/index', '[Defaults]\nnotifications=Tethys.ogg\n[notifications]\nTethys.ogg=Tethys\n');
const argon = put('second/sounds/vibeos/notifications/Argon.ogg');
const own = put('apps/own.oga');
const first = `${root}/first`, second = `${root}/second`, empty = `${root}/empty`;
GLib.mkdir_with_parents(empty, 0o755);

// ---- choice ---------------------------------------------------------------------------------------------------------

check('the index names the default', defaultSound([first, second]) === tethys, defaultSound([first, second]));
check('without an index, Argon', defaultSound([second]) === argon, defaultSound([second]));
check('nothing installed: no default', defaultSound([empty]) === null);
check('empty: the default', chosenSound('', [second]) === argon);
check('"default": the default', chosenSound('default', [second]) === argon);
check('a file URI chosen', chosenSound(GLib.filename_to_uri(tethys, null), [second]) === tethys);
check('a path chosen', chosenSound(tethys, [second]) === tethys);
check('a file that is not there: the default', chosenSound(`file://${root}/gone.ogg`, [second]) === argon);
check('not a URI at all: the default', chosenSound('Tethys', [second]) === argon);
check('None: none', chosenSound(NONE, [second]) === null);
check('nothing installed: undefined', chosenSound('', [empty]) === undefined);

const themed = {file: null, name: 'message-new-instant'};
check('a theme sound asked for: the chosen file', same(soundFor(themed, tethys, [second]), {file: tethys}));
check('... the default', same(soundFor(themed, '', [second]), {file: argon}));
check('... None: nothing', soundFor(themed, NONE, [second]) === null);
check('... nothing installed: the theme\'s', same(soundFor(themed, '', [empty]), {name: 'message-new-instant'}));
check('an app\'s own file plays as it is', same(soundFor({file: own, name: null}, tethys, [second]), {file: own}));
check('... with None too', same(soundFor({file: own, name: null}, NONE, [second]), {file: own}));
check('... over a theme name beside it', same(soundFor({file: own, name: 'bell'}, '', [second]), {file: own}));
check('no sound asked for: none', soundFor({file: null, name: null}, tethys, [second]) === null);
check('no request: none', soundFor(null, '', [second]) === null);

// what VibeOS's apps and freedesktop's theme ask for: a notification's names, and the names under them
for (const name of ['message-new-instant', 'message', 'message-new-email', 'message-new-instant-sms',
    'dialog-information', 'dialog-warning', 'dialog-question', 'dialog-error', 'bell', 'bell-terminal',
    'bell-window-system', 'window-attention', 'window-attention-active'])
    check(`${name} is a notification's`, isNotificationName(name));
// a call's, an alarm's, a system event's, an action's, an alert's: the theme's own
for (const name of ['phone-incoming-call', 'phone-outgoing-calling', 'phone-outgoing-busy', 'phone-hangup',
    'phone-failure', 'alarm-clock-elapsed', 'complete-download', 'complete-media-burn', 'suspend-error', 'battery-low',
    'battery-caution', 'power-plug', 'device-added', 'network-connectivity-lost', 'camera-shutter',
    'message-sent-instant', 'message-sent-email', 'messages', 'bells', '', null])
    check(`${name} is not a notification's`, !isNotificationName(name));
for (const name of ['phone-incoming-call', 'phone-outgoing-calling', 'alarm-clock-elapsed', 'complete-download',
    'suspend-error']) {
    const request = {file: null, name};
    check(`${name}: the theme's, not the chosen sound`, same(soundFor(request, tethys, [second]), {name}));
    check(`${name}: the theme's with None too`, same(soundFor(request, NONE, [second]), {name}));
}
check('dialog-warning: the chosen sound', same(soundFor({file: null, name: 'dialog-warning'}, tethys, [second]),
    {file: tethys}));
check('bell, None: nothing', soundFor({file: null, name: 'bell'}, NONE, [second]) === null);

// ---- quiet ----------------------------------------------------------------------------------------------------------

check('Sound mode, nothing else: plays', quiet({}) === null);
check('Vibrate: silent', quiet({profile: 'quiet'}) === 'profile quiet');
check('Mute: silent', quiet({profile: 'silent'}) === 'profile silent');
check('Do Not Disturb: silent', quiet({dnd: true}) === 'do not disturb');
check('a call: silent', quiet({inCall: true}) === 'call');
check('the app\'s sounds off: silent', quiet({enableSound: false}) === 'app sounds off');
check('low urgency: silent', quiet({urgency: 0}) === 'low urgency');
check('critical urgency: plays', quiet({urgency: 2}) === null);
check('the app in front: silent', quiet({focused: true}) === 'app in front');

// ---- posted ---------------------------------------------------------------------------------------------------------

// MessageTray.Sound's fields, as notificationDaemon.js makes one
class Sound {
    constructor(file, name) {
        this._soundFile = file ? Gio.File.new_for_path(file) : null;
        this._soundName = name;
    }
}

const Notification = GObject.registerClass({
    Properties: {
        'sound': GObject.ParamSpec.jsobject('sound', null, null, GObject.ParamFlags.READWRITE),
    },
    Signals: {'destroy': {param_types: [GObject.TYPE_UINT]}},
}, class Notification extends GObject.Object {
    constructor(source, {file = null, name = null, urgency = 1, resident = false} = {}) {
        super();
        this.source = source;
        this.urgency = urgency;
        this.resident = resident;
        this.sound = new Sound(file, name);
    }

    // a Notify for it again: notificationDaemon.js sets a new Sound each time
    update({file = null, name = null} = {}) {
        this.sound = new Sound(file, name);
    }

    destroy() {
        this.emit('destroy', 0);
        this.source.notifications = this.source.notifications.filter(n => n !== this);
    }
});

// an app as the shell has it (a Shell.App): known by its desktop id. Two of one id are one app, as after a language
// change, when the shell's lookup gives a new Shell.App for a running app while its window keeps the one it had
const shellApp = id => ({get_id: () => id});

const Source = GObject.registerClass({
    Signals: {'notification-added': {param_types: [GObject.TYPE_OBJECT]}},
}, class Source extends GObject.Object {
    constructor(title, app = null) {
        super();
        this.title = title;
        this.app = app;
        this.policy = {enableSound: true};
        this.notifications = [];
    }

    // what FdoNotificationDaemonSource does with a new one: its properties first, then addNotification
    post(options) {
        const n = new Notification(this, options);
        this.notifications.push(n);
        this.emit('notification-added', n);
        return n;
    }
});

const Tray = GObject.registerClass({
    Signals: {
        'source-added': {param_types: [GObject.TYPE_OBJECT]},
        'source-removed': {param_types: [GObject.TYPE_OBJECT]},
    },
}, class Tray extends GObject.Object {
    constructor() {
        super();
        this.sources = [];
    }

    getSources() {
        return this.sources;
    }

    add(source) {
        this.sources.push(source);
        this.emit('source-added', source);
    }

    remove(source) {
        this.sources = this.sources.filter(s => s !== source);
        this.emit('source-removed', source);
    }
});

async function posted() {
    const settings = new Gio.Settings({schema_id: 'vibeos.Shell'});
    const feedbackd = new Gio.Settings({schema_id: 'org.sigxcpu.feedbackd'});
    const desktop = new Gio.Settings({schema_id: 'org.gnome.desktop.notifications'});
    const calls = {busy: false};
    const played = [];
    const lines = [];
    let front = null;
    const tray = new Tray();
    const messages = new Source('Messaging', shellApp('vibeos.Messaging.desktop'));
    tray.add(messages);
    // an old notification, there before the shell's module: its next Notify plays
    const old = messages.post({name: 'message-new-instant'});
    const ns = new NotifySound({
        tray, settings, notifications: desktop, feedbackd, calls, focusApp: () => front, dirs: [first, second],
        play: what => played.push(what), log: line => lines.push(line),
    });
    const settle = async () => {
        await sleep(30);
        const got = played.splice(0);
        return got;
    };

    check('nothing for what was there before', same(await settle(), []));
    old.update({name: 'message-new-instant'});
    check('an old one updated: the default (the index\'s Tethys)', same(await settle(), [{file: tethys}]),
        lines.at(-1));

    const n = messages.post({name: 'message-new-instant'});
    check('a new one plays once, after the Notify', played.length === 0 && same(await settle(), [{file: tethys}]));
    n.update({name: 'message-new-instant'});
    check('replaced: once again', same(await settle(), [{file: tethys}]));
    n.update({name: 'message-new-instant'});
    n.update({name: 'message-new-instant'});
    check('two Notifys before the shell is idle: once', same(await settle(), [{file: tethys}]));

    settings.set_string(NOTIFICATION_KEY, GLib.filename_to_uri(argon, null));
    n.update({name: 'message-new-instant'});
    check('the key read live: Argon', same(await settle(), [{file: argon}]));
    settings.set_string(NOTIFICATION_KEY, `file://${root}/gone.ogg`);
    n.update({name: 'message-new-instant'});
    check('a file that is not there: the default', same(await settle(), [{file: tethys}]));
    settings.set_string(NOTIFICATION_KEY, NONE);
    n.update({name: 'message-new-instant'});
    check('None: nothing', same(await settle(), []), lines.at(-1));
    n.update({file: own});
    check('None, an app\'s own file: that file', same(await settle(), [{file: own}]));
    settings.reset(NOTIFICATION_KEY);
    n.update({});
    check('a Notify that asks for no sound: nothing', same(await settle(), []));

    feedbackd.set_string('profile', 'quiet');
    n.update({name: 'message-new-instant'});
    check('Vibrate: nothing', same(await settle(), []), lines.at(-1));
    feedbackd.set_string('profile', 'silent');
    n.update({file: own});
    check('Mute: nothing, an app\'s own file neither', same(await settle(), []));
    feedbackd.reset('profile');
    desktop.set_boolean('show-banners', false);
    n.update({name: 'message-new-instant'});
    check('Do Not Disturb: nothing', same(await settle(), []), lines.at(-1));
    desktop.reset('show-banners');
    calls.busy = true;
    n.update({name: 'message-new-instant'});
    check('in a call: nothing', same(await settle(), []), lines.at(-1));
    calls.busy = false;
    messages.policy.enableSound = false;
    n.update({name: 'message-new-instant'});
    check('the app\'s sounds off: nothing', same(await settle(), []));
    messages.policy.enableSound = true;
    messages.post({name: 'message-new-instant', urgency: 0});
    check('low urgency: nothing', same(await settle(), []));
    front = messages.app;
    messages.post({name: 'message-new-instant', resident: true});
    check('resident, the app in front: nothing', same(await settle(), []), lines.at(-1));
    messages.post({name: 'message-new-instant'});
    check('not resident, the app in front: plays', same(await settle(), [{file: tethys}]));
    // front: the language changed with Messaging in front; its window keeps the Shell.App it had, its source's is
    // the new one of the same id
    front = shellApp('vibeos.Messaging.desktop');
    check('front: two Shell.Apps of one id (the test\'s own)', front !== messages.app &&
        front.get_id() === messages.app.get_id());
    messages.post({name: 'message-new-instant', resident: true});
    check('front: after a language change, resident, the app in front: nothing', same(await settle(), []),
        lines.at(-1));
    messages.post({name: 'message-new-instant'});
    check('front: ... not resident: plays', same(await settle(), [{file: tethys}]));
    front = shellApp('vibeos.Clock.desktop');
    messages.post({name: 'message-new-instant', resident: true});
    check('front: resident, another app in front: plays', same(await settle(), [{file: tethys}]), lines.at(-1));
    front = null;
    messages.post({name: 'message-new-instant', resident: true});
    check('front: resident, no app in front: plays', same(await settle(), [{file: tethys}]), lines.at(-1));

    // rings: the Phone's incoming call as apps/dialer/src/notifier.c posts it (resident, critical, no sound asked for:
    // the Phone rings itself). The shell hears of the call over the bus (CallWatch), maybe after the notification, so
    // it is silent before the call is seen too.
    const phone = new Source('Phone', shellApp('vibeos.Dialer.desktop'));
    tray.add(phone);
    const incoming = phone.post({urgency: 2, resident: true});
    check('rings: the Phone\'s incoming call, the call not seen yet: nothing', same(await settle(), []), lines.at(-1));
    calls.busy = true;                  // ringing in is a call (sounds.js callUp: INCOMING, RINGING_IN)
    incoming.update({});
    check('rings: ... seen, the notification posted again: nothing', same(await settle(), []));
    const other = new Source('Another phone app');
    tray.add(other);
    messages.post({name: 'message-new-instant'});
    messages.post({file: own});
    other.post({name: 'phone-incoming-call'});
    check('rings: while it rings, a message, an app\'s own file, another app\'s ring: nothing',
        same(await settle(), []), lines.slice(-3).join('; '));
    phone.post({urgency: 1, resident: true});           // answered: the ongoing call's
    check('rings: the ongoing call\'s notification: nothing', same(await settle(), []));
    calls.busy = false;
    incoming.destroy();

    // the call missed: the Phone's "Missed call" asks for message-new-instant, after the ring, when its Calls
    // property says no call is up (apps/dialer/src/calls.c end_call): the default notification sound, once
    const missed = phone.post({name: 'message-new-instant', resident: true});
    check('rings: the missed call: the default notification sound, once', same(await settle(), [{file: tethys}]));
    missed.update({});                                  // shown again (the service restarted): it asks for none
    check('rings: ... shown again: nothing', same(await settle(), []));
    calls.busy = true;                                  // another call rings, or is up
    phone.post({name: 'message-new-instant', resident: true});
    check('rings: a call missed while another rings: nothing', same(await settle(), []), lines.at(-1));
    calls.busy = false;
    missed.destroy();

    // the Clock's ringing alarm as apps/clock/src/clock-notifier.c posts it (resident, critical, no sound asked for:
    // the klaxon is the Clock's), and again when it is snoozed and rings again
    const clock = new Source('Clock', shellApp('vibeos.Clock.desktop'));
    tray.add(clock);
    const alarm = clock.post({urgency: 2, resident: true});
    check('rings: the Clock\'s ringing alarm: nothing over the klaxon', same(await settle(), []));
    alarm.update({});
    check('rings: ... rung again: nothing', same(await settle(), []));
    front = shellApp('vibeos.Clock.desktop');
    alarm.update({});
    check('rings: ... the Clock in front: nothing', same(await settle(), []));
    front = null;
    alarm.destroy();

    // another app's call, alarm and system sounds: the theme's, the chosen notification sound or None not used
    settings.set_string(NOTIFICATION_KEY, GLib.filename_to_uri(argon, null));
    other.post({name: 'alarm-clock-elapsed'});
    other.post({name: 'phone-incoming-call'});
    other.post({name: 'complete-download'});
    check('rings: another app\'s alarm, call and download: the theme\'s', same(await settle(),
        [{name: 'alarm-clock-elapsed'}, {name: 'phone-incoming-call'}, {name: 'complete-download'}]));
    settings.set_string(NOTIFICATION_KEY, NONE);
    other.post({name: 'alarm-clock-elapsed'});
    other.post({name: 'dialog-warning'});
    check('rings: None: the alarm the theme\'s, a dialog-warning nothing', same(await settle(),
        [{name: 'alarm-clock-elapsed'}]));
    settings.reset(NOTIFICATION_KEY);
    other.post({name: 'dialog-information'});
    other.post({name: 'dialog-error'});
    other.post({name: 'bell'});
    check('rings: dialog-information, dialog-error and bell: the default notification sound', same(await settle(),
        [{file: tethys}, {file: tethys}, {file: tethys}]));
    tray.remove(phone);
    tray.remove(clock);
    tray.remove(other);

    const gone = messages.post({name: 'message-new-instant'});
    gone.destroy();
    check('taken away before it is looked at: nothing', same(await settle(), []));
    gone.update({name: 'message-new-instant'});
    check('... and let go of', same(await settle(), []));

    const later = new Source('Calendar');
    tray.add(later);
    later.post({name: 'message-new-instant'});
    check('a source added later is followed', same(await settle(), [{file: tethys}]));
    tray.remove(later);
    later.post({name: 'message-new-instant'});
    check('... and a source removed is not', same(await settle(), []));

    ns.destroy();
    n.update({name: 'message-new-instant'});
    messages.post({name: 'message-new-instant'});
    check('destroyed: nothing more', same(await settle(), []));
}

const loop = new GLib.MainLoop(null, false);
posted().catch(e => {
    check('posted ran', false, `${e}\n${e.stack}`);
}).finally(() => {
    GLib.spawn_command_line_sync(`rm -rf ${GLib.shell_quote(root)}`);
    print(failures ? `${failures} failed` : 'all passed');
    loop.quit();
});
loop.run();
System.exit(failures ? 1 : 0);
