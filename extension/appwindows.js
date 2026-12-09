// An app's windows, and whether two Shell.Apps are the same app: by the app's id (its desktop file's), never by its
// name, and whichever Shell.App object the shell has for it.
//
// The shell can have two for one running app. Its app system reads every app's entry again whenever the apps' files
// change, or any file directly in the user's config directory does (GLib's GAppInfoMonitor), and drops from its
// lookup every app whose entry reads differently now, its name among others (shell-app-system.c, app_is_stale),
// running or not. A new language makes every translated name read differently, and Settings writes the config
// directory's user-dirs.locale as it changes the language, so after a change every running app's windows stay with
// the Shell.App they were tracked to, while lookup_app() gives a new one, with no window. A launch went by the new
// one's windows: none, so the launcher started the app again, its activation reached the running app, which brought
// its window up and made none, and the splash waited 15 s for a window that never came (owner, 12-07: Files started
// in German, the language set to English, Files from the launcher stuck, from recents fine).
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';

// whether a and b are one app
export function sameApp(a, b) {
    return !!a && !!b && (a === b || a.get_id() === b.get_id());
}

// whether win is one of app's
export function isAppWindow(win, app) {
    return !!win && sameApp(Shell.WindowTracker.get_default().get_window_app(win), app);
}

// app's normal windows, as Shell.App's get_windows() orders them (the ones showing first, then the newest): its own,
// then the ones another Shell.App of its id has
export function appWindows(app) {
    const normal = w => w.get_window_type() === Meta.WindowType.NORMAL;
    const own = app.get_windows().filter(normal);
    const others = Shell.AppSystem.get_default().get_running()
        .filter(a => a !== app && sameApp(a, app))
        .flatMap(a => a.get_windows())
        .filter(w => normal(w) && !own.includes(w))
        .sort((a, b) => Number(b.showing_on_its_workspace()) - Number(a.showing_on_its_workspace()) ||
            b.get_user_time() - a.get_user_time());
    return [...own, ...others];
}
