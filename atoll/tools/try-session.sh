#!/bin/sh
# try-session.sh SESSION [MINUTES]: switch the phone's automatic login to SESSION (atoll, vibeos, gnome) and restart
# GDM, so it logs in there at once; with MINUTES, switch back to the session it had after that long, unless
# try-session.sh runs again before (each run cancels the pending switch back).
# try-session.sh status: the automatic login's session, the running shell's mode, a pending switch back.
#
# For trying Atoll's session on a phone whose daily session is VibeOS's: the first switch always with MINUTES, so a
# session that does not come up (or takes the network with it) is undone without SSH. Runs as root, on the phone.
# What it changes: AccountsService's Session of GDM's AutomaticLogin user, and GDM's restart ends the running session.
set -eu
UNIT=atoll-try-session-back
conf=/etc/gdm3/daemon.conf
user=$(sed -n 's/^ *AutomaticLogin *= *//p' "$conf" | head -n 1)
[ -n "$user" ] || { echo "try-session: no AutomaticLogin in $conf" >&2; exit 1; }
obj=/org/freedesktop/Accounts/User$(id -u "$user")
current() {
	busctl get-property org.freedesktop.Accounts "$obj" org.freedesktop.Accounts.User Session | sed 's/^s "\(.*\)"$/\1/'
}

case ${1:?SESSION (atoll, vibeos, gnome) or status} in
status)
	echo "automatic login: $user, session $(current)"
	echo "shell: $(ps -o args= -C gnome-shell | grep -o -- '--mode=[a-z-]*' | head -n 1)"
	systemctl list-timers --no-legend "$UNIT.timer" | grep -q . &&
		echo "switch back: $(systemctl show -P Description "$UNIT.service")," \
			"$(systemctl list-timers --no-legend "$UNIT.timer" | awk '{print $1, $2, $3}')" ||
		echo "switch back: none pending"
	exit 0
	;;
esac
to=$1
minutes=${2:-}
[ "$(id -u)" -eq 0 ] || { echo "try-session: run as root" >&2; exit 1; }
[ -f "/usr/share/wayland-sessions/$to.desktop" ] || { echo "try-session: no session $to" >&2; exit 1; }
case $minutes in '' | *[!0-9]*) [ -z "$minutes" ] || { echo "try-session: MINUTES is a number" >&2; exit 1; } ;; esac

from=$(current)
systemctl stop "$UNIT.timer" 2>/dev/null || true
systemctl reset-failed "$UNIT.timer" "$UNIT.service" 2>/dev/null || true
if [ -n "$minutes" ]; then
	self=$(readlink -f "$0")
	systemd-run --quiet --unit="$UNIT" --description="to $from" --on-active="${minutes}min" --timer-property=AccuracySec=10s \
		/bin/sh "$self" "$from"
	echo "switch back to $from in $minutes min"
fi
busctl call org.freedesktop.Accounts "$obj" org.freedesktop.Accounts.User SetSession s "$to"
[ "$(current)" = "$to" ] || { echo "try-session: AccountsService still says $(current)" >&2; exit 1; }
echo "automatic login: $user into $to (was $from); restarting GDM"
logger -t try-session "automatic login into $to (was $from), GDM restarts"
systemctl restart gdm3 2>/dev/null || systemctl restart gdm
