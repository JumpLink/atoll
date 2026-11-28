#!/bin/sh
# test-login.sh DICTATE SCHEMA AUTOSTART...: Vibe as the session starts it at login. Every AUTOSTART entry (what is
# installed in /etc/xdg/autostart) is started, all at once, its Exec's vibeos-dictate being DICTATE: systemd's
# xdg-autostart generator starts the session's entries (gnome-session 51), and it applies no condition here. It reads
# no X-GNOME-AutostartCondition, and an AutostartCondition needs gnome-systemd-autostart-condition, which the image
# does not have: without it the unit is started all the same. So an entry with either fails the test: it would start
# at every login whatever it says. Then:
#
#   - a phone just installed (Vibe's introduction due, Announce calls off): the introduction is shown (the owner's
#     design: Vibe speaks as soon as the phone starts), and its window, out of sight and idle, closes, and with it the
#     app: no vibeos-dictate is left. Nothing here has the display's focus (no keyboard), as nothing of Vibe has it
#     under the lock screen at login, no voice speaks (none is installed) and nothing is heard (no speech model): the
#     introduction was never shown, so it is still due (first-run still true, and the app says so: "still to come").
#     Shown (its window in front, its voice saying a step, words heard) it would be over for good at once, however
#     far it got: it plays once per install. That is not tried here: no display here gives a window the focus;
#   - a phone set up (the introduction over, Announce calls off): no vibeos-dictate is left, and no window was shown;
#   - Announce calls on, the introduction over: exactly one vibeos-dictate is left, and it never showed a window;
#   - Announce calls on, the introduction due: exactly one is left, and its introduction's window has closed.
#
# "Left" is once that has settled, at most DICTATE_TEST_WAIT s (300: an emulated arm64 build is slow to start) after
# the start. The app closes a window out of sight after DICTATE_TEST_UNSEEN_S s, which the test sets to 10.
#
# Everything is the test's own: a headless weston of a phone's size, a D-Bus (the system bus too), HOME, the XDG
# directories and the settings (GSettings' keyfile backend, SCHEMA compiled). Without weston, dbus-daemon,
# glib-compile-schemas or gsettings the test is skipped (77). DICTATE_TEST_WRAPPER runs the app (qemu-aarch64 -L ROOT
# for an arm64 build on a PC). Its files are kept where it says when a case fails, or always with DICTATE_TEST_KEEP=1.
set -u
DICTATE=$1
SCHEMA=$2
shift 2
ENTRIES="$*"
WAIT=${DICTATE_TEST_WAIT:-300}

skip () {
	echo "test-login: skipped: $*"
	exit 77
}
for tool in weston dbus-daemon dbus-send glib-compile-schemas gsettings; do
	command -v $tool > /dev/null || skip "no $tool"
done

T=$(mktemp -d "${TMPDIR:-/tmp}/vibe-login.XXXXXX")
RUN=$T/run
mkdir -p "$RUN" "$T/home" "$T/schemas" "$T/no-data" "$T/no-plugins"
chmod 700 "$RUN"
PIDS=
APPS=
FAILED=
trap 'for p in $APPS $PIDS; do kill "$p" 2> /dev/null || true; done' EXIT
fail () {
	echo "test-login: FAIL: $*"
	FAILED=1
}

cp "$SCHEMA" "$T/schemas/" && glib-compile-schemas "$T/schemas" || {
	echo "test-login: $SCHEMA does not compile"
	exit 1
}

# the bus: no services to start, so nothing of the system's runs for the test
cat > "$T/bus.conf" << EOF
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:path=$RUN/bus</listen>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
EOF
dbus-daemon --config-file="$T/bus.conf" --nofork --nopidfile > "$T/bus.log" 2>&1 &
PIDS="$PIDS $!"
env XDG_RUNTIME_DIR="$RUN" HOME="$T/home" weston --no-config --backend=headless --renderer=pixman --shell=kiosk \
	--width=360 --height=761 --scale=1 --socket=vibe-login --idle-time=0 > "$T/display.log" 2>&1 &
PIDS="$PIDS $!"
for _ in $(seq 100); do
	[ -S "$RUN/bus" ] && [ -S "$RUN/vibe-login" ] && break
	sleep 0.1
done
[ -S "$RUN/bus" ] && [ -S "$RUN/vibe-login" ] || {
	echo "test-login: no display or bus (see $T)"
	exit 1
}

# settings HOME ARGS: gsettings on the case's settings
settings () {
	h=$1
	shift
	env -i PATH="$PATH" HOME="$h" XDG_CONFIG_HOME="$h/config" XDG_DATA_DIRS="$T/no-data" \
		GSETTINGS_SCHEMA_DIR="$T/schemas" GSETTINGS_BACKEND=keyfile gsettings "$@"
}

# alive: how many of the case's apps still run
alive () {
	n=0
	for p in $APPS; do
		kill -0 "$p" 2> /dev/null && n=$((n + 1))
	done
	echo $n
}

# count PATTERN: the lines in the case's logs that have PATTERN
count () {
	cat "$home"/app-*.log 2> /dev/null | grep -cF "$1"
}

# owned: whether the case's Vibe has its name on the bus
owned () {
	env -i DBUS_SESSION_BUS_ADDRESS="unix:path=$RUN/bus" dbus-send --session --print-reply \
		--dest=org.freedesktop.DBus / org.freedesktop.DBus.NameHasOwner string:vibeos.Agent 2> /dev/null |
		grep -q 'boolean true'
}

SHOWN='window: shown'
CLOSED='window: out of sight and idle'
SEEN='intro: shown ('
DUE='intro: it went with nobody there: still to come'

# login NAME FIRST_RUN ANNOUNCE_CALLS LEFT: the session starting with those settings; LEFT vibeos-dictate must remain
login () {
	name=$1 first=$2 calls=$3 left=$4
	home=$T/$name
	mkdir -p "$home/config/glib-2.0/settings" "$home/data" "$home/cache"
	printf '[vibeos/Dictate]\nfirst-run=%s\nannounce-calls=%s\n' "$first" "$calls" \
		> "$home/config/glib-2.0/settings/keyfile"
	APPS=
	n=0
	for entry in $ENTRIES; do
		[ "$(sed -n 's/^Hidden=//p' "$entry")" = true ] && continue
		condition=$(sed -n 's/^\(X-GNOME-\)\{0,1\}AutostartCondition=//p' "$entry")
		[ -z "$condition" ] ||
			fail "$name: $(basename "$entry") has a condition the session does not apply: $condition"
		# shellcheck disable=SC2046 # the Exec line's words, the program first
		set -- $(sed -n 's/^Exec=//p' "$entry")
		[ "$1" = vibeos-dictate ] || {
			fail "$entry starts $1, not vibeos-dictate"
			return
		}
		shift
		n=$((n + 1))
		# shellcheck disable=SC2086 # DICTATE_TEST_WRAPPER: a command and its arguments
		env -i PATH="$PATH" HOME="$home" XDG_RUNTIME_DIR="$RUN" XDG_CONFIG_HOME="$home/config" \
			XDG_DATA_HOME="$home/data" XDG_CACHE_HOME="$home/cache" WAYLAND_DISPLAY=vibe-login GDK_BACKEND=wayland \
			GDK_DEBUG=no-portals GSK_RENDERER=cairo DBUS_SESSION_BUS_ADDRESS="unix:path=$RUN/bus" \
			DBUS_SYSTEM_BUS_ADDRESS="unix:path=$RUN/bus" GSETTINGS_BACKEND=keyfile GSETTINGS_SCHEMA_DIR="$T/schemas" \
			NO_AT_BRIDGE=1 GTK_A11Y=none LANG=C.UTF-8 LANGUAGE= GST_REGISTRY_FORK=no \
			GST_REGISTRY_1_0="$home/cache/gst-registry.bin" GST_PLUGIN_SYSTEM_PATH_1_0="$T/no-plugins" \
			DICTATE_TEST_UNSEEN_S=10 \
			${DICTATE_TEST_WRAPPER:-} "$DICTATE" "$@" > "$home/app-$n.log" 2>&1 &
		APPS="$APPS $!"
	done
	echo "test-login: $name: the session started $n entries (first-run $first, announce-calls $calls)"
	# settled: none left; or the one left has its name, and its introduction's window, if there was one, is closed
	# (with no introduction, 30 s more for a window that should not come)
	start=$(date +%s)
	since=
	while [ $(($(date +%s) - start)) -lt "$WAIT" ]; do
		running=$(alive)
		if [ "$running" = 0 ]; then
			break
		elif [ "$left" = 1 ] && [ "$running" = 1 ] && owned; then
			if [ "$first" = true ]; then
				[ "$(count "$CLOSED")" -ge 1 ] && break
			else
				since=${since:-$(date +%s)}
				[ $(($(date +%s) - since)) -ge 30 ] && break
			fi
		fi
		sleep 1
	done
	sleep 2
	running=$(alive)
	shown=$(count "$SHOWN")
	closed=$(count "$CLOSED")
	ok=1
	if [ "$running" != "$left" ]; then
		fail "$name: $running vibeos-dictate still run after $(($(date +%s) - start)) s, not $left (see $home)"
		ok=
	fi
	if [ "$first" = true ] && [ "$shown" = 0 ]; then
		fail "$name: the introduction was due, but no window was shown at login (see $home)"
		ok=
	fi
	if [ "$first" = false ] && [ "$shown" != 0 ]; then
		fail "$name: the introduction was over, yet a window was shown at login (see $home)"
		ok=
	fi
	if [ "$shown" != "$closed" ]; then
		fail "$name: $shown windows shown, $closed closed out of sight: a window is left (see $home)"
		ok=
	fi
	if [ "$first" = true ] && [ "$(settings "$home" get vibeos.Dictate first-run)" != true ]; then
		fail "$name: the introduction, unheard and unseen, is no longer due (see $home)"
		ok=
	fi
	if [ "$first" = true ] && [ "$(count "$SEEN")" != 0 ]; then
		fail "$name: the introduction says it was shown, with nothing here to show it to (see $home)"
		ok=
	fi
	if [ "$first" = true ] && [ "$shown" != 0 ] && [ "$(count "$DUE")" != "$shown" ]; then
		fail "$name: $shown introductions went unseen, $(count "$DUE") said they are still to come (see $home)"
		ok=
	fi
	if grep -q 'CRITICAL' "$home"/app-*.log 2> /dev/null; then
		fail "$name: criticals (see $home)"
		ok=
	fi
	[ -n "$ok" ] && echo "test-login: ok: $name: $running left, $shown windows shown and closed"
	for p in $APPS; do
		kill "$p" 2> /dev/null || true
		wait "$p" 2> /dev/null
	done
}

login installed true false 0
login set-up false false 0
login announce-calls false true 1
login announce-calls-intro true true 1

if [ -n "$FAILED" ] || [ -n "${DICTATE_TEST_KEEP:-}" ]; then
	echo "test-login: the test's files are in $T"
else
	rm -rf "$T"
fi
[ -z "$FAILED" ]
