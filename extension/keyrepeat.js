// A held key's autorepeat, as mutter makes it from org.gnome.desktop.peripherals.keyboard: a key still down `delay` ms
// after its press repeats every `interval` ms until it is let go. mutter repeats a key from its own state of the keys,
// whatever becomes of the key's events after it, so a repeat is the shell's one sign that a key is really still down: a
// key whose release never reached the shell (a grab that never asked for it, a release taken by another binding mode
// than the press's) stops repeating all the same. power.js takes the power key as held only while it repeats, chord.js
// a volume key; mutter repeats only the key pressed last, so a key is taken as let go only once its repeat is overdue
// while it is the last one pressed.
import Gio from 'gi://Gio';

const SCHEMA = 'org.gnome.desktop.peripherals.keyboard';
// a repeat this much later than it was due is one that is not coming: the key was let go
const REPEAT_SLACK_MS = 250;

let settings;

// {delay, interval, slack} in ms, or null when keys do not repeat (or the schema is not installed): then only a key's
// release says it was let go
export function keyRepeat() {
    if (settings === undefined) {
        const schema = Gio.SettingsSchemaSource.get_default()?.lookup(SCHEMA, true);
        settings = schema ? new Gio.Settings({settings_schema: schema}) : null;
    }
    if (!settings?.get_boolean('repeat'))
        return null;
    return {delay: settings.get_uint('delay'), interval: settings.get_uint('repeat-interval'), slack: REPEAT_SLACK_MS};
}

// whether a key pressed and not let go is down still at `now` (ms), from when it was last seen (its press, or its last
// repeat: `repeated`) and the key pressed since (`other`: another key took the repeat over, and nothing is overdue)
export function stillDown(seenAt, repeated, now, other = false) {
    const r = keyRepeat();
    if (!r || other)
        return true;
    return now - seenAt <= (repeated ? r.interval : r.delay) + r.slack;
}
