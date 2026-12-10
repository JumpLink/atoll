#!/bin/sh
# shell.sh, the simulator container's command (atoll-sim start runs it): GNOME Shell Mobile in Atoll's mode, as the
# 6T's session runs it, with control.js as its automation script (org.atoll.Sim on its session bus).
#
#   /src  the tree, read-only: the mode file, shell@atoll, VibeOS's extension (extension/) and its settings schemas
#   /sim  the simulator's state, kept between starts: home, the session bus's socket (bus), shell.log, shots/
#
# Like the tests' headless shell (tests/headless-shell.sh): a system bus of its own with the GDM and hostnamed
# stand-in (tests/session-mode-gdm.js, a handset: GNOME Shell Mobile's phone layout), settings in a keyfile under
# /sim. The Atoll session's app switch (session/atoll-hide-replaced-apps) is made into /run/sim/atoll and put first
# in XDG_DATA_DIRS, as /etc/profile.d/atoll-data-dirs.sh does on the phone.
#
# SIM_MONITOR  the virtual monitor, logical pixels (360x780: the 6T's panel at scale 3)
# SIM_WINDOW   1: mutter's devkit shows the monitor as a window on the host's Wayland display (HOST_WAYLAND, a socket
#              path), mouse and keyboard there; otherwise headless
# SIM_LOCKED   1: the session stays on its lock screen at the start, as on the phone; otherwise it is unlocked
set -eu
src=/src
pkg=$src/atoll
sim=/sim
r=/run/sim
shell=/opt/gnome-mobile/bin/gnome-shell
schemas=/opt/gnome-mobile/share/glib-2.0/schemas
[ -x "$shell" ] || { shell=/usr/bin/gnome-shell; schemas=; }

rm -rf "$r"
mkdir -p /run/systemd/seats "$sim/home" "$sim/data" "$sim/config" "$sim/cache" "$sim/shots" \
	"$r/share/gnome-shell/modes" "$r/share/gnome-shell/extensions" "$r/schemas"
mkdir -m 700 "$r/run"
rm -f "$sim/bus"
cp "$pkg/session/atoll.json" "$r/share/gnome-shell/modes/"
cp -r "$pkg/shell-atoll" "$r/share/gnome-shell/extensions/shell@atoll"
cp -r "$src/extension" "$r/share/gnome-shell/extensions/shell@vibeos"
cp "$src"/libvibeos/data/*.gschema.xml "$r/schemas/" 2>/dev/null || true
glib-compile-schemas "$r/schemas"
ATOLL_APPS_TABLE=$pkg/session/apps ATOLL_DATA_DIR=$r/atoll sh "$pkg/session/atoll-hide-replaced-apps"

dbus-daemon --session --address="unix:path=$r/system_bus" --nofork --nopidfile > /dev/null 2>&1 &
i=0
until [ -S "$r/system_bus" ]; do
	i=$((i + 1))
	[ $i -lt 300 ] || { echo "no system bus" >&2; exit 1; }
	sleep 0.1
done
DBUS_SYSTEM_BUS_ADDRESS="unix:path=$r/system_bus" CHASSIS=handset gjs -m "$pkg/tests/session-mode-gdm.js" \
	> "$r/gdm.log" 2>&1 &
i=0
until grep -q ready "$r/gdm.log"; do
	i=$((i + 1))
	[ $i -lt 300 ] || { echo "no GDM stand-in: $(cat "$r/gdm.log")" >&2; exit 1; }
	sleep 0.1
done

# headless: a virtual monitor of the given size; the devkit makes its own (two monitors otherwise, one unseen)
set -- --headless --virtual-monitor "${SIM_MONITOR:-360x780}"
[ "${SIM_WINDOW:-}" != 1 ] || set -- --devkit --devkit-args "--monitor-size ${SIM_MONITOR:-360x780}"
# the apps: no portal answers on this bus (GTK waits for one); SIM_GSK, GTK's renderer (cairo under qemu-user, where
# the software renderer is too slow for GL). Glycin (the shell's PNG encoder for screenshots, the apps' image loader)
# runs its loaders in bwrap, which cannot make its namespaces inside a rootless container: without the sandbox
exec env -i PATH=/usr/bin:/bin HOME="$sim/home" XDG_RUNTIME_DIR="$r/run" XDG_DATA_HOME="$sim/data" \
	XDG_CONFIG_HOME="$sim/config" XDG_CACHE_HOME="$sim/cache" XDG_CURRENT_DESKTOP=GNOME \
	XDG_DATA_DIRS="$r/atoll:/usr/share/vibeos:$r/share:/usr/local/share:/usr/share" \
	XDG_CONFIG_DIRS="$r/atoll/xdg:/etc/xdg" \
	GSETTINGS_BACKEND=keyfile GSETTINGS_SCHEMA_DIR="$r/schemas${schemas:+:$schemas}" \
	LANG="${SIM_LANG:-C.UTF-8}" GDK_DEBUG=no-portals GLYCIN_DISABLE_SANDBOX=i-know-the-risks ${SIM_GSK:+GSK_RENDERER=$SIM_GSK} \
	${HOST_WAYLAND:+WAYLAND_DISPLAY=$HOST_WAYLAND} \
	ATOLL_SIM_UNLOCK=$([ "${SIM_LOCKED:-}" = 1 ] && echo 0 || echo 1) \
	DBUS_SYSTEM_BUS_ADDRESS="unix:path=$r/system_bus" \
	SIM_WINDOW="${SIM_WINDOW:-}" \
	dbus-run-session -- sh -c '
		echo "$DBUS_SESSION_BUS_ADDRESS" > /sim/bus
		# the devkit shows the virtual monitor as a PipeWire screencast stream: a PipeWire for this session only
		if [ "$SIM_WINDOW" = 1 ]; then
			pipewire > /sim/pipewire.log 2>&1 &
			wireplumber >> /sim/pipewire.log 2>&1 &
		fi
		exec "$@"' sh \
	"$shell" "$@" --wayland --no-x11 --mode=atoll \
	--automation-script "$src/atoll/sim/control.js" > "$sim/shell.log" 2>&1
