// Notification sounds, as Android plays them: when a notification is posted, whether or not it peeks (the lock screen,
// the open shade and a snoozed app's heads-up hold the card back, never the sound), instead of when GNOME's banner or
// the heads-up shows it (headsup.js no longer plays it).
//
// What plays: a notification that names a file of its own (the sound-file hint) plays that file, as it is; one that
// asks for a sound theme's notification sound (sound-name, as freedesktop's message-new-instant: NOTIFICATION_NAMES)
// plays the phone's default notification sound, vibeos.Shell's notification-sound (Settings > Sound > Default
// notification sound): a file, else the default, Argon (vibeos-sounds), else the sound theme's sound it asked for.
// None (notification-sound 'none') plays nothing for those. Any other theme name, a call's (phone-incoming-call,
// phone-outgoing-calling), an alarm's (alarm-clock-elapsed) or a system event's (complete-download, suspend-error),
// plays the theme's own sound, as GNOME plays it, None or not. A notification that asks for no sound plays none.
//
// What VibeOS's apps send: Messages its choice of the key as its own file (apps/messaging/src/sms-service.c), so None
// is silent there too; Calendar message-new-instant for its default, else its own file (reminders-main.c). The Phone
// and the Clock ask for no sound (apps/dialer/src/notifier.c, apps/clock/src/clock-notifier.c): their notifications
// come with the ring and the klaxon the apps play themselves, so a call or an alarm never sounds twice. A missed
// call is the one that does, message-new-instant, once, posted after the ring stopped and the Phone's Calls property
// said so (apps/dialer/src/calls.c end_call), so that the call rule below does not hold it back.
//
// Silent, always: in feedbackd's Vibrate and Mute modes, in Do Not Disturb (org.gnome.desktop.notifications
// show-banners off), during a call, a ringing one too (CallWatch, sounds.js; the heads-up still shows), for an app
// whose sound alerts are off (its policy),
// for a low-urgency notification, and for a resident notification of the app in front, which GNOME acknowledges at
// once (FdoNotificationDaemonSource) and shows no banner for.
//
// Each Notify sets the notification's sound anew (notificationDaemon.js, a new MessageTray.Sound each time), and a
// replaced notification is the same object: a new one is seen through its source's notification-added, a replaced one
// through notify::sound. Both are looked at once the Notify is done (an idle), when its urgency, resident and app are
// set. MessageTray.Sound keeps the request in _soundFile (a Gio.File) and _soundName.
//
// Played by the compositor's sound player (global.display.get_sound_player(): libcanberra, the event role), as GNOME
// plays a notification's sound. Nothing here sets a volume or moves a stream.
//
// The flag file $XDG_RUNTIME_DIR/vibeos-sound-log (or VIBEOS_SOUND_LOG=1) logs each one, as sounds.js's sounds.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

import {sameApp} from './appwindows.js';
import {FlagFile} from './flagfile.js';
import {CallWatch, SCHEMA} from './sounds.js';

export const NOTIFICATION_KEY = 'notification-sound';
export const NONE = 'none';
const DEFAULT = 'default';
const KIND = 'notifications';           // vibeos-sounds' directory and index group (sounds/vibeos/...)
const DEFAULT_FILE = 'Argon.ogg';       // LineageOS's ro.config.notification_sound, when the index does not say
const FEEDBACKD_SCHEMA = 'org.sigxcpu.feedbackd';
const DESKTOP_NOTIFICATIONS = 'org.gnome.desktop.notifications';
const URGENCY_LOW = 0;                  // MessageTray.Urgency.LOW

const isFile = path => path !== null && GLib.file_test(path, GLib.FileTest.IS_REGULAR);

// a file URI's or an absolute path's path, or null
function pathOf(setting) {
    if (setting.startsWith('/'))
        return setting;
    try {
        return GLib.filename_from_uri(setting)[0];
    } catch (e) {
        return null;
    }
}

// vibeos-sounds' default notification sound in @dirs (data dirs): the index's [Defaults], else Argon; a path or null
export function defaultSound(dirs = GLib.get_system_data_dirs()) {
    for (const dir of dirs) {
        let name = null;
        try {
            const index = new GLib.KeyFile();
            index.load_from_file(GLib.build_filenamev([dir, 'sounds', 'vibeos', 'index']), GLib.KeyFileFlags.NONE);
            name = index.get_value('Defaults', KIND).trim();
        } catch (e) {
            // no index here, or no default in it
        }
        if (!name || name.includes('/'))
            name = DEFAULT_FILE;
        const path = GLib.build_filenamev([dir, 'sounds', 'vibeos', KIND, name]);
        if (isFile(path))
            return path;
    }
    return null;
}

// the phone's default notification sound for @setting (notification-sound): the file set, else (empty, 'default', a
// file that is not there) the default; a path, or null for none, or undefined when no sound is installed
export function chosenSound(setting, dirs = GLib.get_system_data_dirs()) {
    if (setting === NONE)
        return null;
    if (setting && setting !== DEFAULT) {
        const path = pathOf(setting);
        if (isFile(path))
            return path;
    }
    return defaultSound(dirs) ?? undefined;
}

// The sound theme's names that are a notification's sound, from freedesktop's sound naming spec: a message
// (message-new-instant, message-new-email), a dialog's notice (information, warning, question, error), the bell, a
// window asking for attention. A name stands for the names under it too, as the theme looks them up
// (message-new-instant-foo falls back to message-new-instant). Not message-sent-*, the sound of sending one.
const NOTIFICATION_NAMES = ['message', 'dialog-information', 'dialog-warning', 'dialog-question', 'dialog-error',
    'bell', 'window-attention'];
const NOT_NOTIFICATION_NAMES = ['message-sent'];

const under = (name, root) => name === root || name.startsWith(`${root}-`);

// whether the theme sound @name is a notification's, which plays the phone's default notification sound
export function isNotificationName(name) {
    return !!name && NOTIFICATION_NAMES.some(root => under(name, root)) &&
        !NOT_NOTIFICATION_NAMES.some(root => under(name, root));
}

// what a notification plays, or null for nothing: {file} or {name} (a sound theme's). @request its own: {file, name}
export function soundFor(request, setting, dirs = GLib.get_system_data_dirs()) {
    if (request?.file)
        return {file: request.file};
    if (!request?.name)
        return null;
    if (!isNotificationName(request.name))
        return {name: request.name};
    const chosen = chosenSound(setting, dirs);
    if (chosen === null)
        return null;
    return chosen ? {file: chosen} : {name: request.name};
}

// why a notification is silent, or null
export function quiet({profile = 'full', dnd = false, inCall = false, enableSound = true, urgency = 1,
    focused = false}) {
    if (profile === 'quiet' || profile === 'silent')
        return `profile ${profile}`;
    if (dnd)
        return 'do not disturb';
    if (inCall)
        return 'call';
    if (!enableSound)
        return 'app sounds off';
    if (urgency === URGENCY_LOW)
        return 'low urgency';
    if (focused)
        return 'app in front';
    return null;
}

// the compositor's sound player, as MessageTray.Sound plays
function shellPlay(what) {
    const player = globalThis.global.display.get_sound_player();
    if (what.file)
        player.play_from_file(Gio.File.new_for_path(what.file), 'Notification sound', null);
    else
        player.play_from_theme(what.name, 'Notification sound', null);
}

export class NotifySound {
    // everything but @tray can be replaced, for the tests: @settings vibeos.Shell's, @notifications
    // org.gnome.desktop.notifications', @feedbackd feedbackd's, @calls {busy}, @focusApp () => the app in front,
    // @play (what) => void, @log a function that takes a line, @dirs the data dirs
    constructor({tray, settings, notifications, feedbackd, calls, focusApp, play, log, dirs} = {}) {
        const source = Gio.SettingsSchemaSource.get_default();
        const lookup = id => source?.lookup(id, true) ? new Gio.Settings({schema_id: id}) : null;
        this._settings = settings === undefined ? lookup(SCHEMA) : settings;
        this._notifications = notifications === undefined ? lookup(DESKTOP_NOTIFICATIONS) : notifications;
        this._feedbackd = feedbackd === undefined ? lookup(FEEDBACKD_SCHEMA) : feedbackd;
        this._calls = calls ?? new CallWatch();
        this._ownCalls = !calls;
        this._focusApp = focusApp ?? (() => null);
        this._play = play ?? shellPlay;
        this._dirs = dirs ?? null;
        this._flag = log ? null : new FlagFile('vibeos-sound-log');
        this._log = log ?? (line => {
            if (this._flag.on || GLib.getenv('VIBEOS_SOUND_LOG'))
                console.log(`vibeos-sound: ${line}`);
        });
        this._tray = tray;
        this._sources = new Map();      // source -> its handler ids
        this._watched = new Map();      // notification -> its handler ids
        this._pending = new Set();      // posted, to be looked at once the Notify is done
        this._idleId = 0;
        this._trayIds = [
            tray.connect('source-added', (_t, s) => this._track(s)),
            tray.connect('source-removed', (_t, s) => this._untrack(s)),
        ];
        for (const s of tray.getSources())
            this._track(s);
    }

    _track(source) {
        if (this._sources.has(source))
            return;
        this._sources.set(source, [source.connect('notification-added', (_s, n) => {
            this._watch(n);
            this._post(n);
        })]);
        // already there: their next Notify is a post
        for (const n of source.notifications ?? [])
            this._watch(n);
    }

    _untrack(source) {
        for (const id of this._sources.get(source) ?? [])
            source.disconnect(id);
        this._sources.delete(source);
        for (const n of source.notifications ?? [])
            this._unwatch(n);
    }

    _watch(n) {
        if (this._watched.has(n))
            return;
        this._watched.set(n, [
            n.connect('notify::sound', () => this._post(n)),
            n.connect('destroy', () => this._unwatch(n)),
        ]);
    }

    _unwatch(n) {
        for (const id of this._watched.get(n) ?? [])
            n.disconnect(id);
        this._watched.delete(n);
        this._pending.delete(n);
    }

    _post(n) {
        this._pending.add(n);
        this._idleId ||= GLib.idle_add(GLib.PRIORITY_HIGH_IDLE, () => {
            this._idleId = 0;
            const posted = [...this._pending];
            this._pending.clear();
            for (const p of posted)
                this.consider(p);
            return GLib.SOURCE_REMOVE;
        });
    }

    // the notification @n was just posted: its sound, unless it is to be silent
    consider(n) {
        const sound = n.sound;
        const request = {file: sound?._soundFile?.get_path?.() ?? null, name: sound?._soundName ?? null};
        const setting = this._settings?.get_string(NOTIFICATION_KEY) ?? '';
        const what = soundFor(request, setting, this._dirs ?? GLib.get_system_data_dirs());
        const title = n.source?.title ?? '';
        if (!what) {
            if (request.file || request.name)
                this._log(`notification "${title}" silent (none)`);
            return null;
        }
        const app = n.source?.app ?? null;
        const reason = quiet({
            profile: this._feedbackd?.get_string('profile') ?? 'full',
            dnd: this._notifications ? !this._notifications.get_boolean('show-banners') : false,
            inCall: this._calls.busy,
            enableSound: n.source?.policy?.enableSound ?? true,
            urgency: n.urgency,
            // by the app's id: after a language change the app in front (its window's) is another Shell.App than
            // its notifications' source's (appwindows.js)
            focused: !!n.resident && sameApp(this._focusApp(), app),
        });
        if (reason) {
            this._log(`notification "${title}" silent (${reason})`);
            return null;
        }
        try {
            this._play(what);
        } catch (e) {
            console.warn(`vibeos: notification sound failed: ${e.message}`);
            return null;
        }
        this._log(`notification "${title}" ${what.file ? `file ${what.file}` : `theme ${what.name}`}`);
        return what;
    }

    destroy() {
        if (this._idleId)
            GLib.source_remove(this._idleId);
        this._idleId = 0;
        for (const id of this._trayIds)
            this._tray.disconnect(id);
        for (const s of [...this._sources.keys()])
            this._untrack(s);
        for (const n of [...this._watched.keys()])
            this._unwatch(n);
        this._pending.clear();
        if (this._ownCalls)
            this._calls.destroy?.();
        this._flag?.destroy();
    }
}
