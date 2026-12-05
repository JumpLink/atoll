#!/bin/sh
# vibeos-dock on stand-ins: a copy of it whose display status (/sys/class/drm), hooks (/etc/vibeos-dock.d) and off
# switch (/run/vibeos-dock.off) are the test's, with systemctl, busctl (logind: the phone session's LockedHint and
# Timestamp) and sleep standing in. Docked only once the phone is unlocked (owner, 12-05): with a display connected
# and the phone locked it waits, the phone's session running (started if need be), and docks once LockedHint says
# unlocked (after a lock, or on a session older than its STARTUP); the display unplugged meanwhile ends the wait
# undocked. $1: the session project's source directory. Needs only a POSIX shell, sed and timeout.
set -eu
src=$1
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
fail=0

mkdir "$t/bin"
sed -e "s#/run/vibeos-dock.off#$t/off#g" -e "s#/sys/class/drm#$t/drm#g" -e "s#/etc/vibeos-dock.d#$t/dock.d#g" \
	"$src/vibeos-dock" > "$t/vibeos-dock"
for p in /run/vibeos-dock.off /sys/class/drm /etc/vibeos-dock.d; do
	! grep -qF "$p" "$t/vibeos-dock" || { echo "vibeos-dock: $p left in the copy"; exit 1; }
done
for p in "$t/off" "$t/drm" "$t/dock.d"; do
	grep -qF "$p" "$t/vibeos-dock" || { echo "vibeos-dock: $p not in the copy: the script changed"; exit 1; }
done

# systemctl: a unit is active while $S/active/UNIT is there; vibeos.service's main process is 1234 while it is
cat > "$t/bin/systemctl" <<'EOF'
#!/bin/sh
case $1 in
show) if [ -e "$S/active/vibeos.service" ]; then echo 1234; else echo 0; fi ;;
is-active) [ -e "$S/active/$3" ] ;;
start) echo "start $2" >> "$S/log"; : > "$S/active/$2" ;;
*) echo "systemctl $*" >> "$S/log"; exit 1 ;;
esac
EOF
# busctl: logind. LockedHint answers line N of $S/hints at its Nth read (then the last line again), and at the read
# $S/unplug-at the display is unplugged
cat > "$t/bin/busctl" <<'EOF'
#!/bin/sh
case $2 in
call) [ "$8" = 1234 ] && echo 'o "/org/freedesktop/login1/session/_31"' ;;
get-property)
	case $6 in
	LockedHint)
		n=$(($(cat "$S/n") + 1))
		echo $n > "$S/n"
		v=$(sed -n "${n}p" "$S/hints")
		[ -n "$v" ] || v=$(tail -n 1 "$S/hints")
		[ "$n" != "$(cat "$S/unplug-at" 2>/dev/null)" ] || echo disconnected > "$S/drm/card0-DP-1/status"
		echo "b $v" ;;
	Timestamp) echo "t $(cat "$S/born")" ;;
	esac ;;
esac
EOF
printf '#!/bin/sh\nexit 0\n' > "$t/bin/sleep"
chmod 755 "$t/bin/systemctl" "$t/bin/busctl" "$t/bin/sleep"

# NAME DISPLAY ACTIVE HINTS AGE [UNPLUG_AT]: a run of vibeos-dock with the display connected or disconnected, the
# units in ACTIVE (comma-separated, or -) active, LockedHint's answers HINTS (comma-separated), the phone's session
# AGE seconds old; its log (hooks and starts) then in $t/NAME/log, LockedHint's reads in $t/NAME/n
run() {
	S=$t/$1
	mkdir -p "$S/active" "$S/drm/card0-DP-1" "$S/drm/card0-DSI-1"
	echo "$2" > "$S/drm/card0-DP-1/status"
	echo connected > "$S/drm/card0-DSI-1/status"
	rm -f "$t/drm"
	ln -s "$S/drm" "$t/drm"
	[ "$3" = - ] || for u in $(echo "$3" | tr , ' '); do : > "$S/active/$u"; done
	echo "$4" | tr , '\n' > "$S/hints"
	echo $(( ($(date +%s) - $5) * 1000000 )) > "$S/born"
	echo 0 > "$S/n"
	[ -z "${6:-}" ] || echo "$6" > "$S/unplug-at"
	: > "$S/log"
	rm -rf "$t/dock.d"
	mkdir "$t/dock.d"
	printf '#!/bin/sh\necho "hook $1" >> "%s/log"\n' "$S" > "$t/dock.d/hook"
	chmod 755 "$t/dock.d/hook"
	export S
	PATH=$t/bin:$PATH timeout 20 sh "$t/vibeos-dock" || echo "exit $?" >> "$S/log"
}

check() {
	if [ "$2" = "$3" ]; then
		echo "PASS $1"
	else
		echo "FAIL $1: $(echo "$3" | tr '\n' ';') (wanted $(echo "$2" | tr '\n' ';'))"
		fail=1
	fi
}

log() {
	tr '\n' ';' < "$t/$1/log"
}

run undocked disconnected vibeos.service true 300
check 'no display: the phone session, nothing started, LockedHint not asked' 'hook disconnected;0' \
	"$(log undocked)$(cat "$t/undocked/n")"

run locked connected vibeos.service true,true,false 300
check 'plugged into a locked phone: docked only at its unlock' 'hook connected;start gnome-desktop.service;3' \
	"$(log locked)$(cat "$t/locked/n")"

run unlocked connected vibeos.service false 300
check 'plugged into an unlocked phone: docked at once' 'hook connected;start gnome-desktop.service;1' \
	"$(log unlocked)$(cat "$t/unlocked/n")"

run young connected vibeos.service false,false,true,false 10
check 'a session just started, not locked yet: waits for its lock and its unlock' \
	'hook connected;start gnome-desktop.service;4' "$(log young)$(cat "$t/young/n")"

run unplugged connected vibeos.service true,true,true 300 2
check 'unplugged while it waits: the phone session, never docked' 'hook connected;2' \
	"$(log unplugged)$(cat "$t/unplugged/n")"

run nosession connected - true,false 300
check 'no phone session yet: started, then docked at its unlock' \
	'hook connected;start vibeos.service;start gnome-desktop.service;2' "$(log nosession)$(cat "$t/nosession/n")"

run docked connected gnome-desktop.service true 300
check 'docked already: no wait' 'hook connected;0' "$(log docked)$(cat "$t/docked/n")"

: > "$t/off"
run switched connected vibeos.service false 300
check 'switched off (/run/vibeos-dock.off): nothing' '0' "$(log switched)$(cat "$t/switched/n")"

[ $fail = 0 ] && echo "all passed" || echo FAILED
exit $fail
