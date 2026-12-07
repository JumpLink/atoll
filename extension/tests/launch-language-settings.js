// Settings' language change, as launch-language.js needs it (apps/settings/src/ns-system.c switch_language, and
// libvibeos's vibeos_locale_set_session): gjs -m launch-language-settings.js LOCALE. In that order:
//   - user-dirs.locale in the config directory (user_dirs_locale): Settings writes it there, and the shell's
//     GAppInfoMonitor watches that directory, so the shell reads every app's entry again, in the language it has by
//     then (5 s later: ShellAppCache)
//   - systemd's user manager: none on the test's bus; Settings goes on without it as well
//   - the bus's activation environment (UpdateActivationEnvironment)
//   - vibeos.Locale.Changed at /vibeos/Locale, the session's environment (vibeos_locale_session_environment: LANG, the
//     variables in front of it emptied, the Formats region's left to the language), which the shell follows
//     (language.js)
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

const locale = ARGV[0];
const env = [`LANG=${locale}`, 'LANGUAGE=', 'LC_ALL=', 'LC_MESSAGES=',
    'LC_TIME=', 'LC_NUMERIC=', 'LC_MONETARY=', 'LC_MEASUREMENT=', 'LC_PAPER='];

const short = locale.slice(0, locale.search(/[.@]|$/));
GLib.file_set_contents(GLib.build_filenamev([GLib.get_user_config_dir(), 'user-dirs.locale']), short);
const bus = Gio.DBus.session;
const activation = Object.fromEntries(env.map(e => e.split('=', 2)));
bus.call_sync('org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus', 'UpdateActivationEnvironment',
    new GLib.Variant('(a{ss})', [activation]), null, Gio.DBusCallFlags.NONE, 5000, null);
bus.emit_signal(null, '/vibeos/Locale', 'vibeos.Locale', 'Changed', new GLib.Variant('(as)', [env]));
bus.flush_sync(null);
print(`settings: the session in ${locale}`);
