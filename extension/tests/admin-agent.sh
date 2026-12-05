#!/bin/sh
# admin-agent.sh SOURCE_DIR CASE [SHELL [SHOTS [WxH [DENSITY]]]]: the lock screen's polkit agent takes polkit's object
# path over from GNOME Shell's own (authprompt.js) as the session starts. A headless GNOME Shell of the test's own, in
# the vibeos session mode (session/gdm/vibeos.json), starts the whole extension; admin-agent.js, its automation script,
# checks the takeover and an admin prompt after it (what is checked is there). CASE:
#   in-order      the shell's record of its components on written before the extension starts
#   late-record   the record still empty as the extension takes over, GNOME's agent on already
#   refused       in order, and polkitd refuses the lock screen's agent twice before it takes it
#   ssh           in order, and then Settings' SSH switch (pkexec of /usr/libexec/vibeos-ssh) as polkitd decides it:
#                 with a PIN, a pattern, and Swipe (the owner, 12-05: "same as installing apps")
# admin-agent-hooks.js goes in the test's copy of the extension, imported first: it sets the order (the extension's
# modules wait for the record in-order, the record is held back late-record) and traces the shell's agents.
# A stand-in polkitd (admin-agent-polkitd.js) is on a system bus of the test's own; polkit finds the shell's session as
# it always does (logind's files under /run/systemd: on a desk with none for the user, a test rig gives it one). For
# a check (the ssh case) it decides as polkitd does: the tree's 45-vibeos-swipe.rules first, for the test's user in the
# active local session, then the action's defaults from its policy (org.vibeos.ssh.policy.in), and asks the agent only
# when they say auth_*. The secret's files are the test's own: the group file (the user in sudo, and in vibeos-swipe
# only once the ssh case puts it there) and no record of the password's form (lock-type says it).
# polkit's helper is a stand-in that authorizes 1234 (authprompt.js's newSession() changed in the test's copy), and
# vibeos-auth one that knows the PIN 1234. SHELL as in auth-prompt.sh (/opt/gnome-mobile/bin/gnome-shell with
# GSETTINGS_SCHEMA_DIR=/opt/gnome-mobile/share/glib-2.0/schemas on a VibeOS phone); pictures go to SHOTS when given.
# WxH is the phone's 1080x2280 by default, at DENSITY 3 (VIBEOS_DENSITY). VIBEOS_TEST_SLOW=N stretches the test's own
# waits N times (an emulated shell).
#
# Not run by meson: it starts a whole shell. Everything it runs is its own (a session bus and a stand-in system bus,
# the runtime directory, HOME and XDG directories in a temporary directory, settings in memory): it never touches a
# session that is running, nor polkit.
set -eu
src=$(cd "$1" && pwd)
case=${2:?case}
shell=${3:-gnome-shell}
shots=${4:-}
size=${5:-1080x2280}
density=${6:-3}
here=$(cd "$(dirname "$0")" && pwd)
case $case in in-order | late-record | refused | ssh) ;;
*) echo "admin-agent: no case $case" >&2; exit 2 ;;
esac
t=$(mktemp -d)
bus=
trap 'set +e; [ -z "$bus" ] || kill "$bus" 2>/dev/null; rm -rf "${t:?}"' EXIT
mkdir "$t/schemas" "$t/home" "$t/data" "$t/config" "$t/cache" "$t/shots" "$t/share" "$t/share/gnome-shell" \
	"$t/share/gnome-shell/modes" "$t/share/gnome-shell/extensions"
mkdir -m 700 "$t/run"
ext=$t/share/gnome-shell/extensions/shell@vibeos
cp -a "$src" "$ext"
cp "$src/../session/gdm/vibeos.json" "$t/share/gnome-shell/modes/"
cp "$here/admin-agent.js" "$here/admin-agent-polkitd.js" "$t/"
cp "$here/admin-agent-hooks.js" "$ext/"
cp "$src/../vibeos-launcher/data/vibeos.Shell.gschema.xml" "$t/schemas/"
glib-compile-schemas "$t/schemas"
printf '#!/bin/sh\nread -r secret\n[ "$secret" = 1234 ]\n' > "$t/vibeos-auth"
chmod 755 "$t/vibeos-auth"
# the secret's group file and root's record of the form, the test's own; the Swipe rule and the SSH switch's policy as
# installed, for the stand-in polkitd
printf 'sudo:x:27:%s\nvibeos-swipe:x:990:\n' "$(id -un)" > "$t/group"
mkdir "$t/forms"
cp "$src/../auth/data/45-vibeos-swipe.rules" "$t/"
sed 's#@libexecdir@#/usr/libexec#g' "$src/../apps/settings/data/org.vibeos.ssh.policy.in" > "$t/org.vibeos.ssh.policy"

# FILE OLD NEW: FILE's one line that is OLD, NEW in its place
swap() {
	[ "$(grep -cxF -- "$2" "$1")" = 1 ] || { echo "admin-agent: $2 is not in $1 once" >&2; exit 1; }
	old=$2 new=$3 awk '$0 == ENVIRON["old"] { print ENVIRON["new"]; next } { print }' "$1" > "$1.new"
	mv "$1.new" "$1"
}
# admin-agent-hooks.js before anything else the extension imports
line="import './admin-agent-hooks.js';" awk '!done && /^import / { print ENVIRON["line"]; done = 1 } { print }' \
	"$ext/extension.js" > "$ext/extension.js.new"
mv "$ext/extension.js.new" "$ext/extension.js"
grep -qx "import './admin-agent-hooks.js';" "$ext/extension.js" || { echo "admin-agent: no hooks" >&2; exit 1; }
swap "$ext/authprompt.js" \
	'    return new PolkitAgent.Session({identity: Polkit.UnixUser.new_for_name(user), cookie});' \
	'    return globalThis.adminAgentHelper(user, cookie);'
# the start cover's deadline and exit past the test's end (a whole start takes minutes in an emulated shell)
sed -i -E 's/^(export const (LOCK_DEADLINE_S|EXIT_AFTER_S) = ).*;$/\1900;/' "$ext/startcover.js"
[ "$(grep -cE '^export const (LOCK_DEADLINE_S|EXIT_AFTER_S) = 900;$' "$ext/startcover.js")" = 2 ] ||
	{ echo "admin-agent: the start cover's times not set" >&2; exit 1; }
sed -i -E "s#^const GP_AUTH = \[.*\];\$#const GP_AUTH = ['$t/vibeos-auth'];#" "$ext/secret.js"
grep -qF "const GP_AUTH = ['$t/vibeos-auth'];" "$ext/secret.js" || { echo "admin-agent: GP_AUTH not set" >&2; exit 1; }
swap "$ext/secret.js" "const FORM_DIR = '/var/lib/vibeos/screen-lock';" "const FORM_DIR = '$t/forms';"
swap "$ext/secret.js" \
	"    constructor({groupFile = '/etc/group', stateFile = null, helpers = GP_AUTH, user = GLib.get_user_name()," \
	"    constructor({groupFile = '$t/group', stateFile = null, helpers = GP_AUTH, user = GLib.get_user_name(),"

dbus-daemon --session --address="unix:path=$t/run/system_bus" --nofork --nopidfile >/dev/null 2>&1 &
bus=$!
sleep 0.5
# the stand-in polkitd, answering before the shell starts
ready='gjs -m "$1/admin-agent-polkitd.js" "$1/polkitd.log" "$2" &
	i=0
	until gdbus introspect --system --dest org.freedesktop.PolicyKit1 --object-path /vibeos/test > /dev/null 2>&1; do
		i=$((i + 1))
		[ $i -lt 300 ] || { echo "admin-agent: no stand-in polkitd" >&2; exit 1; }
		sleep 0.2
	done
	shift 2
	exec "$@"'
env -i PATH=/usr/bin:/bin HOME="$t/home" XDG_RUNTIME_DIR="$t/run" XDG_DATA_HOME="$t/data" \
	XDG_CONFIG_HOME="$t/config" XDG_CACHE_HOME="$t/cache" XDG_STATE_HOME="$t/home/.local/state" \
	XDG_DATA_DIRS="$t/share:/usr/local/share:/usr/share" \
	GSETTINGS_BACKEND=memory GSETTINGS_SCHEMA_DIR="$t/schemas${GSETTINGS_SCHEMA_DIR:+:$GSETTINGS_SCHEMA_DIR}" \
	${GI_TYPELIB_PATH:+GI_TYPELIB_PATH="$GI_TYPELIB_PATH"} ${LD_LIBRARY_PATH:+LD_LIBRARY_PATH="$LD_LIBRARY_PATH"} \
	${VIBEOS_TEST_SLOW:+VIBEOS_TEST_SLOW="$VIBEOS_TEST_SLOW"} \
	LANG=C.UTF-8 NO_AT_BRIDGE=1 GIO_USE_VFS=local GDK_DEBUG=no-portals VIBEOS_DENSITY="$density" AGENT_CASE="$case" \
	AGENT_POLKITD_LOG="$t/polkitd.log" \
	DBUS_SYSTEM_BUS_ADDRESS="unix:path=$t/run/system_bus" \
	dbus-run-session -- sh -c "$ready" sh "$t" "$([ "$case" = refused ] && echo 2 || echo 0)" \
	timeout -k 10 1800 "$shell" --headless --wayland --no-x11 --mode=vibeos --virtual-monitor "$size" \
	--automation-script "$t/admin-agent.js" > "$t/shell.log" 2>&1 || echo "shell exit $?" >> "$t/shell.log"
[ -z "$shots" ] || { mkdir -p "$shots" && cp "$t"/shots/*.png "$t/shell.log" "$t/polkitd.log" "$shots/" 2>/dev/null ||
	true; }
grep '^TEST\|polkit agent\|AuthenticationAgent\|shell exit' "$t/shell.log" || true
if grep -q '^TEST ALL PASSED' "$t/shell.log"; then
	exit 0
fi
grep -A8 'JS ERROR\|Script failed' "$t/shell.log" || tail -30 "$t/shell.log"
exit 1
