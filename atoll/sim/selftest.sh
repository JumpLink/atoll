#!/bin/sh
# selftest.sh ATOLL_SIM [fedora|debian]: the simulator and its remote control, end to end, in a simulator of its own
# (atoll-sim-selftest-IMAGE, removed afterwards). It starts the atoll mode headless, unlocked, at the 6T's logical size,
# and checks that shell@atoll runs, that the app grid holds the apps Atoll switches to, that a screenshot is a PNG of the
# monitor's size, that an app starts, that keys reach it, and that a swipe up from the bottom edge shows the overview.
set -eu
sim=$1
image=${2:-fedora}
export ATOLL_SIM_NAME=atoll-sim-selftest-$image
FAILS=0
ok() { echo "  ok: $*"; }
fail() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }
# KEY of the JSON on stdin, as Python prints it
get() { python3 -c 'import json, sys; d = json.load(sys.stdin)
for k in sys.argv[1].split("."): d = d[int(k)] if isinstance(d, list) else d.get(k) if d else None
print(d)' "$1"; }

trap '"$sim" stop' EXIT
"$sim" stop
echo "atoll-sim, $image:"
"$sim" start --image "$image" > /dev/null || { echo "  FAIL: no simulator"; exit 1; }
s=$("$sim" state)
[ "$(echo "$s" | get mode)" = atoll ] && ok "the shell runs in the atoll mode" || fail "mode $(echo "$s" | get mode)"
[ "$(echo "$s" | get locked)" = False ] && ok "unlocked" || fail "locked"
[ "$(echo "$s" | get atoll.running)" = True ] && ok "shell@atoll runs" || fail "shell@atoll: $(echo "$s" | get atoll)"

# the quick settings are up (the system item: battery, power menu): the shell gives up on all of them for one missing
# typelib, and Atoll's "Restart to Bootloader…" lives in their power menu
[ "$("$sim" eval 'Boolean(Main.panel.statusArea.quickSettings?._system?._systemItem)')" = true ] &&
	ok "the quick settings are set up" || fail "no quick settings (atoll-sim logs | grep 'quick settings')"

# the phone's grid has no dash beside it: the apps Atoll switches to (GNOME's default favourites) are in the grid
missing=$("$sim" eval 'const ids = [...Main.overview._overview.controls._appDisplay._orderedItems].map(i => i.id);
return ["org.gnome.Epiphany", "org.gnome.Nautilus", "org.gnome.Software", "org.gnome.Calculator"]
    .map(a => `${a}.desktop`).filter(a => !ids.includes(a)).join(" ")')
[ "$missing" = '""' ] && ok "the app grid holds Web, Files, Software and Calculator" || fail "not in the app grid: $missing"

shot=$(mktemp --suffix=.png)
"$sim" shot "$shot" > /dev/null
size=$(python3 -c 'import struct, sys; b = open(sys.argv[1], "rb").read(24)
print("%dx%d" % struct.unpack(">II", b[16:24]) if b[:8] == b"\x89PNG\r\n\x1a\n" else "no PNG")' "$shot")
[ "$size" = 360x780 ] && ok "a screenshot: a 360x780 PNG" || fail "the screenshot: $size"
rm -f "$shot"

"$sim" launch org.gnome.Console > /dev/null
s=$("$sim" state)
[ "$(echo "$s" | get windows.0.app)" = org.gnome.Console.desktop ] && [ "$(echo "$s" | get overview)" = False ] &&
	ok "launch: Console's window, the overview hidden" || fail "launch: $(echo "$s" | get windows) overview $(echo "$s" | get overview)"
# a command typed into Console's shell leaves a file: keys reach the app
"$sim" exec rm -f /tmp/atoll-sim-keys
"$sim" type 'touch /tmp/atoll-sim-keys' && "$sim" key Return
i=0
until "$sim" exec test -f /tmp/atoll-sim-keys; do
	i=$((i + 1))
	[ $i -lt 20 ] || break
	sleep 0.5
done
[ $i -lt 20 ] && ok "keys reach the app (a command typed into Console ran)" || fail "keys: the typed command never ran"

"$sim" swipe 180 778 180 350 400
sleep 2
[ "$("$sim" state | get overview)" = True ] && ok "a swipe up from the bottom edge shows the overview" ||
	fail "the swipe: no overview"

[ $FAILS -eq 0 ] && echo "all ok" || echo "$FAILS failed"
exit $FAILS
