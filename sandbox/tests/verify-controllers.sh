#!/bin/bash
# Checks that a game in the sandbox has the game controllers and no other input device, with virtual devices (uinput)
# on this computer: a controller there at the start is there (its event and js nodes, and it reads), a keyboard there
# at the start is not, a controller plugged in while the game runs appears (a working device the moment its name
# does), one unplugged goes, a keyboard plugged in while it runs never appears (also one given the number of a
# controller unplugged just before), and without udev the game runs with none.
#
#   verify-controllers.sh VIBEOS-SANDBOX CONTROLLER-PROBE UINPUT-DEVICE
#
# It makes virtual input devices, so it runs only when asked to: VIBEOS_TEST_VIRTUAL_INPUT=1 (as `meson test` runs it
# in a package build otherwise, it skips there). Needs bubblewrap working for this user, udev running, and write
# access to /dev/uinput, or UINPUT_AS="sudo -n" to make only the virtual devices as root. Without them it skips (77).
# It runs with a home, runtime directory and
# session bus of its own (the bus has only the permission store), and takes everything away at the end. The virtual
# devices are there for about a minute; the controller presses its A button every 100 ms, the keyboard sends nothing.
set -u

VS=${1:?vibeos-sandbox}
PROBE=${2:?controller-probe}
UINPUT=${3:?uinput-device}
APP=vibeos.test.Controllers
UINPUT_AS=${UINPUT_AS:-}
PASS=0
FAIL=0

skip () { echo "SKIP  $*"; exit 77; }
[ "${VIBEOS_TEST_VIRTUAL_INPUT:-}" = 1 ] || skip "makes virtual input devices: VIBEOS_TEST_VIRTUAL_INPUT=1 to run it"
command -v bwrap > /dev/null || skip "no bubblewrap"
command -v udevadm > /dev/null && [ -e /run/udev/control ] || skip "no udev running"
command -v dbus-daemon > /dev/null || skip "no dbus-daemon"
if [ -z "$UINPUT_AS" ] && [ ! -w /dev/uinput ]; then
  skip "/dev/uinput is not writable (UINPUT_AS=\"sudo -n\" makes the virtual devices as root)"
fi
bwrap --unshare-user --ro-bind /usr /usr --symlink usr/lib /lib --symlink usr/lib64 /lib64 --symlink usr/bin /bin \
  true 2> /dev/null || skip "bubblewrap does not run here"

T=$(mktemp -d "${TMPDIR:-/tmp}/verify-controllers.XXXXXX") || exit 1
: "${T:?}"
mkdir -p "$T/home" "$T/run" "$T/services" "$T/dev"
chmod 700 "$T/run"
export HOME="$T/home" XDG_RUNTIME_DIR="$T/run" XDG_DATA_HOME="$T/home/.local/share" XDG_CONFIG_HOME="$T/home/.config" \
  XDG_CACHE_HOME="$T/home/.cache" GSETTINGS_BACKEND=memory NO_AT_BRIDGE=1 GTK_A11Y=none LANG=C.UTF-8
unset WAYLAND_DISPLAY DISPLAY DBUS_SESSION_BUS_ADDRESS

# the session bus: only the permission store, nothing else that could start (no document portal, no dconf)
store=$(sed -n 's/^Exec=//p' /usr/share/dbus-1/services/org.freedesktop.impl.portal.PermissionStore.service 2> /dev/null)
if [ -n "$store" ]; then
  printf '[D-BUS Service]\nName=org.freedesktop.impl.portal.PermissionStore\nExec=%s\n' "$store" \
    > "$T/services/org.freedesktop.impl.portal.PermissionStore.service"
fi
cat > "$T/bus.conf" << EOF
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:dir=$T/run</listen>
  <servicedir>$T/services</servicedir>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
EOF
exec 5< <(dbus-daemon --config-file="$T/bus.conf" --nofork --print-address=1 --print-pid=1 2> "$T/bus.log")
if ! read -r -t 10 DBUS_SESSION_BUS_ADDRESS <&5 || ! read -r -t 10 BUS_PID <&5; then
  # a socket's path is at most 107 bytes: TMPDIR may be too deep
  echo "FAIL  the session bus did not start: $(cat "$T/bus.log")"
  rm -rf "${T:?}"
  exit 1
fi
export DBUS_SESSION_BUS_ADDRESS

# the probe goes in the app's home, which is in the sandbox at $HOME
APP_HOME="$XDG_DATA_HOME/vibeos-sandbox/data/$APP"
mkdir -p "$APP_HOME"
chmod 700 "$APP_HOME"
cp "$PROBE" "$APP_HOME/probe"

DEVICES=""   # name:pid of each virtual device
cleanup () {
  for d in $DEVICES; do unplug "${d%%:*}" 2> /dev/null; done
  exec 7>&- 8<&- 2> /dev/null
  [ -n "${GAME:-}" ] && kill "$GAME" 2> /dev/null && wait "$GAME" 2> /dev/null
  kill "$BUS_PID" 2> /dev/null
  rm -rf "${T:?}"
}
trap cleanup EXIT

check () {   # name, what was expected, what came out
  if [ "$2" = "$3" ]; then
    PASS=$((PASS + 1)); printf 'PASS  %-58s %s\n' "$1" "$3"
  else
    FAIL=$((FAIL + 1)); printf 'FAIL  %-58s expected %s, got %s\n' "$1" "$2" "$3"
  fi
}

# in a process started in the background: none of this shell's descriptors but 0, 1 and 2. Each virtual device goes
# when its pipe's last writer closes it, and that must be this shell alone
close_inherited () {
  local f
  for f in /proc/$BASHPID/fd/*; do
    f=${f##*/}
    [ "$f" -gt 2 ] 2> /dev/null && eval "exec $f>&-" 2> /dev/null
  done
}

# plug NAME pad|keyboard: a virtual device, kept while its pipe is open; its nodes in $T/dev/NAME (one name a line)
plug () {
  mkfifo "$T/dev/$1.in"
  (close_inherited; exec $UINPUT_AS "$UINPUT" "$2") < "$T/dev/$1.in" > "$T/dev/$1.sys" 2> "$T/dev/$1.err" &
  local pid=$!
  # held open from here on: the device goes when this closes
  eval "exec {fd_$1}> \"\$T/dev/\$1.in\""
  DEVICES="$DEVICES $1:$pid"
  for _ in $(seq 50); do [ -s "$T/dev/$1.sys" ] && break; sleep 0.1; done
  udevadm settle -t 10
  local sys
  sys=$(head -n 1 "$T/dev/$1.sys")
  : > "$T/dev/$1"
  for n in "$sys"/event* "$sys"/js*; do
    [ -e "$n" ] && basename "$n" >> "$T/dev/$1"
  done
}
unplug () {
  local fd
  eval "fd=\${fd_$1:-}"
  [ -n "$fd" ] && eval "exec $fd>&-"
  eval "unset fd_$1"
  # (ps, not kill -0: the device's process is root's)
  for d in $DEVICES; do
    [ "${d%%:*}" = "$1" ] || continue
    for _ in $(seq 100); do ps -p "${d#*:}" > /dev/null || break; sleep 0.1; done
    if ps -p "${d#*:}" > /dev/null; then
      FAIL=$((FAIL + 1)); echo "FAIL  the virtual device $1 did not go when its pipe closed"
    else
      wait "${d#*:}" 2> /dev/null
    fi
  done
  DEVICES=$(for d in $DEVICES; do [ "${d%%:*}" = "$1" ] || printf ' %s' "$d"; done)
  udevadm settle -t 10
}
nodes () { cat "$T/dev/$1"; }
event_of () { grep '^event' "$T/dev/$1" | head -n 1; }
js_of () { grep '^js' "$T/dev/$1" | head -n 1; }
rdev () { stat -c '%t:%T' "/dev/input/$1" | { IFS=: read -r a b; printf '%d:%d' "0x$a" "0x$b"; }; }
is_joystick () { udevadm info -q property -n "/dev/input/$1" 2> /dev/null | grep -qx 'ID_INPUT_JOYSTICK=1'; }
# the game controllers' nodes on the host now, as "MAJ:MIN …", sorted: what the sandbox should have, no more
host_controllers () {
  for n in /dev/input/event* /dev/input/js*; do
    [ -e "$n" ] && is_joystick "${n##*/}" && rdev "${n##*/}" && echo
  done | grep . | LC_ALL=C sort | tr '\n' ' ' | sed 's/ $//'
}

# the game, in the sandbox: commands to it on fd 7 (a FIFO in its home: an app's standard input is /dev/null), its
# answers on fd 8. The FIFO is open both ways here, so that nothing waits on a game that did not start
start_game () {   # [command prefix…]
  mkfifo "$APP_HOME/commands" "$T/game.out"
  exec 7<> "$APP_HOME/commands"
  (close_inherited; exec "$@" "$VS" run "$APP" -- "$HOME/probe" "$HOME/commands") > "$T/game.out" 2> "$T/game.err" &
  GAME=$!
  exec 8< "$T/game.out"
}
ask () {
  echo "$1" >&7
  REPLY="(no answer)"
  IFS= read -r -t 20 REPLY <&8
  [ -n "${VERBOSE:-}" ] && echo "      $1 -> $REPLY"
}
stop_game () {
  echo quit >&7
  local status=0
  wait "$GAME" || status=$?
  exec 7>&- 8<&-
  GAME=
  rm -f "$APP_HOME/commands" "$T/game.out"
  [ "$status" = 0 ] || sed 's/^/      /' "$T/game.err"
  return $status
}
has_name () { case " ${2#list} " in *" $1="*) echo yes ;; *) echo no ;; esac; }

echo "== at the start: a controller (pad1) and a keyboard (kbd1)"
plug pad1 pad
plug kbd1 keyboard
PAD1=$(event_of pad1); PAD1_JS=$(js_of pad1); KBD1=$(event_of kbd1)
[ -n "$PAD1" ] && [ -n "$KBD1" ] || { echo "FAIL  no virtual devices: $(cat "$T"/dev/*.err)"; exit 1; }
check "udev: pad1 ($PAD1) is a game controller" yes "$(is_joystick "$PAD1" && echo yes || echo no)"
check "udev: kbd1 ($KBD1) is not" no "$(is_joystick "$KBD1" && echo yes || echo no)"
[ -n "$PAD1_JS" ] || echo "note  pad1 has no js node here (joydev not loaded): its event node only"

start_game
ask list; LIST=$REPLY
check "pad1's event node is in /dev/input" yes "$(has_name "$PAD1" "$LIST")"
[ -n "$PAD1_JS" ] && check "pad1's js node is in /dev/input" yes "$(has_name "$PAD1_JS" "$LIST")"
check "kbd1's event node is not" no "$(has_name "$KBD1" "$LIST")"
check "nothing else of the host's /dev/input (mice, mouse*)" no "$(case "$LIST" in *mice=* | *mouse*) echo yes ;; *) echo no ;; esac)"
ask devices
check "the input devices in /dev are the controllers'" "devices $(host_controllers)" "$REPLY"
ask "read /dev/input/$PAD1"
check "pad1's events read" "read /dev/input/$PAD1 ok" "$REPLY"
if [ -n "$PAD1_JS" ]; then
  ask "read /dev/input/$PAD1_JS"
  check "pad1's js node reads" "read /dev/input/$PAD1_JS ok" "$REPLY"
fi

echo "== plugged in while it runs: a controller (pad2), then a keyboard (kbd2)"
plug pad2 pad
PAD2=$(event_of pad2); PAD2_JS=$(js_of pad2)
ask "wait /dev/input/$PAD2 present"
check "pad2's event node appears" "wait /dev/input/$PAD2 ok" "$REPLY"
ask "created $PAD2"
check "pad2's event node works the moment its name appears" "created $PAD2 lnk>chr:$(rdev "$PAD2")" "$REPLY"
ask "read /dev/input/$PAD2"
check "pad2's events read" "read /dev/input/$PAD2 ok" "$REPLY"
if [ -n "$PAD2_JS" ]; then
  ask "wait /dev/input/$PAD2_JS present"
  check "pad2's js node appears" "wait /dev/input/$PAD2_JS ok" "$REPLY"
fi
plug kbd2 keyboard
KBD2=$(event_of kbd2)
sleep 1
ask list
check "kbd2's event node does not appear" no "$(has_name "$KBD2" "$REPLY")"
ask "created $KBD2"
check "kbd2's name was never created" "created $KBD2 none" "$REPLY"
ask devices
check "the input devices in /dev are the controllers'" "devices $(host_controllers)" "$REPLY"

echo "== unplugged while it runs: pad2, then a keyboard (kbd3) that may get its number; then pad1, there from the start"
PAD2_RDEV=$(rdev "$PAD2")
unplug pad2
ask "wait /dev/input/$PAD2 absent"
check "pad2's event node goes" "wait /dev/input/$PAD2 ok" "$REPLY"
if [ -n "$PAD2_JS" ]; then
  ask "wait /dev/input/$PAD2_JS absent"
  check "pad2's js node goes" "wait /dev/input/$PAD2_JS ok" "$REPLY"
fi
ask devices
check "no node of pad2's is left anywhere in /dev" no "$(case " ${REPLY#devices} " in *" $PAD2_RDEV "*) echo yes ;; *) echo no ;; esac)"
plug kbd3 keyboard
KBD3=$(event_of kbd3)
[ "$KBD3" = "$PAD2" ] && echo "note  kbd3 got pad2's number ($KBD3)" || echo "note  kbd3 is $KBD3 (pad2 was $PAD2)"
sleep 1
ask list
check "kbd3's event node is not there" no "$(has_name "$KBD3" "$REPLY")"
ask devices
check "the input devices in /dev are the controllers'" "devices $(host_controllers)" "$REPLY"
PAD1_RDEV=$(rdev "$PAD1")
unplug pad1
ask "wait /dev/input/$PAD1 absent"
check "pad1's event node goes" "wait /dev/input/$PAD1 ok" "$REPLY"
ask devices
check "no node of pad1's is left anywhere in /dev" no "$(case " ${REPLY#devices} " in *" $PAD1_RDEV "*) echo yes ;; *) echo no ;; esac)"
stop_game; check "the game ends as it was told to" 0 $?
unplug kbd1; unplug kbd2; unplug kbd3

echo "== without udev: a controller (pad3) on the host, udev's data hidden from the sandbox's supervisor"
plug pad3 pad
PAD3=$(event_of pad3)
check "udev: pad3 ($PAD3) is a game controller" yes "$(is_joystick "$PAD3" && echo yes || echo no)"
# the supervisor as it is where udev does not run: the whole system as it is, but nothing in /run/udev (a bubblewrap
# around it, which the sandbox's own bubblewrap runs in)
NO_UDEV="bwrap --dev-bind / / --tmpfs /run/udev --"
if $NO_UDEV sh -c '[ ! -e /run/udev/control ]' 2> /dev/null; then
  start_game $NO_UDEV
  ask list
  check "the game runs, and /dev/input has nothing" "list" "$REPLY"
  ask devices
  check "no input device anywhere in /dev" "devices" "$REPLY"
  stop_game; check "the game ends as it was told to" 0 $?
else
  echo "SKIP  without udev: bubblewrap cannot hide /run/udev here"
fi
unplug pad3

echo "$PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
