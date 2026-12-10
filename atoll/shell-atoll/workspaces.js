// GNOME Shell Mobile on a phone gives every window a workspace of its own and switches apps with a swipe along the
// bottom edge; that needs dynamic workspaces (org.gnome.mutter dynamic-workspaces, true from the shell's schema
// override). VibeOS's session (extension/stack.js) keeps one window stack instead: it writes dynamic-workspaces=false
// and num-workspaces=1 into the user's dconf and restores them only on a clean disable. After a session that ended
// otherwise, the Atoll session found them still set, and the swipe between apps did nothing (measured on the 6T,
// 2026-12-10). The stale values are reset to the default; anything the user set otherwise stays.
// The shell's workspace tracker has read them before any extension is enabled, and resetting them live did not bring
// the swipe back on the 6T (2026-12-10, it came with the next login): the tracker lays out again on its settings'
// change, but asks mutter's prefs, which take the change from a signal of their own in no set order. So the caller
// passes relayout(), run once anything was reset.
import Gio from 'gi://Gio';

const STACK = [
    ['org.gnome.mutter', 'dynamic-workspaces', v => v.get_boolean() === false],
    ['org.gnome.desktop.wm.preferences', 'num-workspaces', v => v.get_int32() === 1],
];

// returns the keys reset, as 'schema key' strings
export function resetStackLeftovers(settingsFor = schema => new Gio.Settings({schema_id: schema}), relayout = () => {}) {
    const reset = [];
    for (const [schema, key, isStack] of STACK) {
        const settings = settingsFor(schema);
        const user = settings.get_user_value(key);
        if (user && isStack(user)) {
            settings.reset(key);
            reset.push(`${schema} ${key}`);
        }
    }
    if (reset.length) {
        console.log(`Atoll: reset the VibeOS session's workspace settings left in dconf: ${reset.join(', ')}`);
        relayout();
    }
    return reset;
}
