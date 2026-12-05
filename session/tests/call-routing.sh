#!/bin/sh
# call-routing.lua (wireplumber/) in this machine's PipeWire and WirePlumber, on a bus and a runtime directory of
# their own, with no hardware: null nodes stand in for the phone's loudspeaker and microphone and for a car's
# hands-free sink and loopback source (as create-loopback-node.lua makes it), and silent pw-cat streams for the apps.
# Checked: which node each app's stream is linked to (a call on the car; the ring alone, a recording alone and a
# role-less app that plays and records stay as WirePlumber links them; Waydroid's play-and-record is a call; a call
# the app keeps on the phone; the car leaving and coming back mid-call), that no target is written into the default
# metadata (WirePlumber would remember it for the app's next stream), and the journal lines. Then the priority rule
# of 60-vibeos-bluetooth.conf, through WirePlumber's own matcher. The profile switch itself (autoswitch) needs a real
# device. $1: the session project's source directory. Skipped (77) without PipeWire's tools on this machine.
set -u
src=$1
for b in pipewire wireplumber wpexec pw-cli pw-cat pw-dump pw-metadata spa-json-dump python3; do
	command -v "$b" > /dev/null || { echo "skipped: no $b here"; exit 77; }
done
# a session bus of its own (WirePlumber's D-Bus parts want one), the test itself run again inside it
if [ -z "${CALL_ROUTING_BUS:-}" ] && command -v dbus-run-session > /dev/null; then
	CALL_ROUTING_BUS=1 exec dbus-run-session -- sh "$0" "$@"
fi
t=$(mktemp -d)
pids=
cleanup() {
	[ -n "${CALL_ROUTING_KEEP:-}" ] && pw-dump > "$t/pw-dump.json" 2> /dev/null
	for p in $pids; do kill "$p" 2> /dev/null; done
	for p in $pids; do wait "$p" 2> /dev/null; done
	# CALL_ROUTING_KEEP=DIR: the daemons' logs and the last graph kept there
	[ -n "${CALL_ROUTING_KEEP:-}" ] && cp "$t"/*.log "$t/pw-dump.json" "$CALL_ROUTING_KEEP/" 2> /dev/null
	rm -rf "$t"
}
trap cleanup EXIT
fail=0
mkdir -m 700 "$t/run" && mkdir -p "$t/config/wireplumber/wireplumber.conf.d" "$t/data/wireplumber/scripts/vibeos" \
	"$t/home" "$t/state"
cp "$src/wireplumber/61-vibeos-call-routing.conf" "$t/config/wireplumber/wireplumber.conf.d/"
cp "$src/wireplumber/scripts/vibeos/call-routing.lua" "$t/data/wireplumber/scripts/vibeos/"
# no hardware to look for, and nothing stored from an earlier run
cat > "$t/config/wireplumber/wireplumber.conf.d/99-test.conf" << 'EOF'
wireplumber.profiles = {
  main = {
    monitor.alsa = disabled
    monitor.alsa-midi = disabled
    monitor.bluez = disabled
    monitor.bluez-midi = disabled
    monitor.v4l2 = disabled
    monitor.libcamera = disabled
  }
}
EOF
export HOME="$t/home" XDG_RUNTIME_DIR="$t/run" XDG_CONFIG_HOME="$t/config" XDG_DATA_HOME="$t/data" \
	XDG_STATE_HOME="$t/state" PIPEWIRE_RUNTIME_DIR="$t/run"
unset PIPEWIRE_REMOTE WIREPLUMBER_DEBUG DISPLAY WAYLAND_DISPLAY
# CALL_ROUTING_DEBUG: WirePlumber's WIREPLUMBER_DEBUG for the run ("s-vibeos-calls:5" for the hook's own lines)
[ -z "${CALL_ROUTING_DEBUG:-}" ] || export WIREPLUMBER_DEBUG="$CALL_ROUTING_DEBUG"
# GIO without gvfs (nothing of it is needed, and its daemon would start on the test's bus)
export GIO_USE_VFS=local

pipewire > "$t/pipewire.log" 2>&1 & pids="$pids $!"
for i in $(seq 50); do [ -S "$t/run/pipewire-0" ] && break; sleep 0.1; done
wireplumber > "$t/wireplumber.log" 2>&1 & pids="$pids $!"
for i in $(seq 100); do grep -q 'call-routing' "$t/wireplumber.log" 2> /dev/null && break
	pw-dump 2> /dev/null | grep -q '"metadata.name": "default"' && break; sleep 0.1; done
sleep 1

node() {	# NAME CLASS PROPS...: a null node that stays after pw-cli
	n=$1 c=$2; shift 2
	pw-cli create-node adapter "{ factory.name = support.null-audio-sink node.name = $n media.class = $c
		audio.position = [ FL FR ] object.linger = true $* }" > /dev/null
}
gone() {	# NAME: the node away
	id=$(pw-dump 2> /dev/null | python3 -I -c '
import json, sys
for o in json.load(sys.stdin):
    if ((o.get("info") or {}).get("props") or {}).get("node.name") == sys.argv[1]: print(o["id"])' "$1")
	[ -n "$id" ] && pw-cli destroy "$id" > /dev/null
}
node test-speaker Audio/Sink device.api = alsa priority.session = 1000 priority.driver = 1000 node.driver = true
node test-mic Audio/Source device.api = alsa priority.session = 2000 priority.driver = 2000
car_on() {
	node bluez_output.test.1 Audio/Sink device.api = bluez5 device.id = 4242 priority.session = 1010
	node bluez_input.test Audio/Source bluez5.loopback = true device.id = 4242 priority.session = 100
}
car_off() { gone bluez_input.test; gone bluez_output.test.1; }
car_on

# APP PROPS: an app, its client's properties (application.process.id and the like) as its context.properties give
# them, which come after what PipeWire fills in itself (PIPEWIRE_PROPS is a stream's, not a client's): one pw-cat
# each way are then one app, as the two clients of an app that plays over PulseAudio and records over PipeWire
app() {
	for c in client client-rt; do
		mkdir -p "$t/apps/$1/pipewire/$c.conf.d"
		printf 'context.properties = { %s }\n' "$2" > "$t/apps/$1/pipewire/$c.conf.d/50-app.conf"
	done
}
# STREAM APP [STREAM-PROPS]: a silent stream of APP's
play() {
	XDG_CONFIG_HOME="$t/apps/$2" pw-cat --playback --raw --rate 48000 --channels 1 --format s16 \
		--properties "{ node.name = $1 ${3:-} }" /dev/zero > /dev/null 2>&1 & pids="$pids $!"
	eval "pid_$(echo "$1" | tr - _)=$!"
}
record() {
	XDG_CONFIG_HOME="$t/apps/$2" pw-cat --record --raw --rate 48000 --channels 1 --format s16 \
		--properties "{ node.name = $1 ${3:-} }" /dev/null > /dev/null 2>&1 & pids="$pids $!"
	eval "pid_$(echo "$1" | tr - _)=$!"
}
stop() { eval "kill \$pid_$(echo "$1" | tr - _)"; }

# the node each stream is linked to: stream -> peer
links() {
	pw-dump 2> /dev/null | python3 -I -c '
import json, sys
objs = json.load(sys.stdin)
name = {o["id"]: ((o.get("info") or {}).get("props") or {}).get("node.name") for o in objs
        if o.get("type") == "PipeWire:Interface:Node"}
for o in objs:
    if o.get("type") == "PipeWire:Interface:Link":
        i = o.get("info") or {}
        a, b = name.get(i.get("output-node-id")), name.get(i.get("input-node-id"))
        print(f"{a} -> {b}")
        print(f"{b} <- {a}")' | sort -u
}
expect() {	# STREAM PEER WHAT
	got=$(links | sed -n "s/^$1 [-<][->] //p" | sort -u | tr '\n' ' ')
	if [ "$got" = "$2 " ]; then
		echo "ok: $3 ($1 with $2)"
	else
		echo "FAIL: $3: $1 is with ${got:-nothing}, not $2"; fail=1
	fi
}
settle() { sleep 1.2; }
journal() {	# TEXT COUNT WHAT
	n=$(grep -c "vibeos: call audio: $1" "$t/wireplumber.log")
	if [ "$n" = "$2" ]; then echo "ok: $3 (\"$1\" x$n)"; else echo "FAIL: $3: \"$1\" x$n, not x$2"; fail=1; fi
}

app chat 'application.process.id = 7001 application.name = chat'
app dialer 'application.process.id = 7002 application.name = dialer'
app vibe 'application.process.id = 7003 application.name = vibe'
app waydroid 'application.process.id = 31 application.process.host = waydroid application.name = audioserver'
app recorder 'application.process.id = 7005 application.name = recorder'
app chat2 'application.process.id = 7006 application.name = chat2'
A=chat B=dialer V=vibe W=waydroid R=recorder P=chat2

# the dialer rings (role, nothing recorded) and Dictate listens (a recording alone, no role): no call
play t-ring "$B" 'media.role = Communication'
record t-vibe "$V"
settle
expect t-vibe test-mic "a recording that is no call stays on the phone's microphone"
expect t-ring bluez_output.test.1 "the ringer plays where the default sink is (the car's media sink)"
journal "a call on" 0 "no call yet"
stop t-ring; stop t-vibe

# an app's call: plays with the role and records
play t-call-play "$A" 'media.role = Communication'
record t-call-rec "$A"
settle
expect t-call-rec bluez_input.test "a call's capture on the car's loopback source"
expect t-call-play bluez_output.test.1 "a call's playback on the car's sink"
journal "a call on" 1 "the journal: the call on the car"
targets=$(pw-metadata -n default 2> /dev/null | grep -c 'target\.')
[ "$targets" = 0 ] && echo "ok: no target in the default metadata" ||
	{ echo "FAIL: $targets targets written into the default metadata"; fail=1; }

# the car leaves mid-call, and comes back
car_off
settle
expect t-call-rec test-mic "the car gone: the call's capture on the phone's microphone"
expect t-call-play test-speaker "the car gone: the call's playback on the loudspeaker"
journal "no call on the hands-free device" 1 "the journal: the call off the car"
car_on
settle
expect t-call-rec bluez_input.test "the car back: the call's capture on it again"
expect t-call-play bluez_output.test.1 "the car back: the call's playback on it again"
journal "a call on" 2 "the journal: the call on the car again"

# the call ends: the app stops recording
stop t-call-rec
settle
journal "no call on the hands-free device" 2 "the journal: the call ended"
stop t-call-play

# an app that plays (no role) and records is no call; Waydroid's audio service doing the same is
play t-rec-play "$R"
record t-rec-rec "$R"
settle
expect t-rec-rec test-mic "a role-less app that plays and records stays on the phone's microphone"
stop t-rec-play; stop t-rec-rec
settle
play t-wd-play "$W"
record t-wd-rec "$W"
settle
expect t-wd-rec bluez_input.test "Waydroid playing and recording: its capture on the car"
expect t-wd-play bluez_output.test.1 "Waydroid playing and recording: its playback on the car"
stop t-wd-rec; stop t-wd-play
settle

# a call the app keeps on the phone (the user's Earpiece or Speaker): off the car although it is the default sink
play t-keep-play "$P" 'media.role = Communication vibeos.call.route = phone'
record t-keep-rec "$P"
settle
expect t-keep-play test-speaker "a call kept on the phone: its playback on the loudspeaker"
expect t-keep-rec test-mic "a call kept on the phone: its capture on the phone's microphone"
stop t-keep-play; stop t-keep-rec
journal "a call on" 3 "the journal: Waydroid's call on the car, the kept one not"

grep -E '^E |call-routing.lua.*(error|attempt)' "$t/wireplumber.log" | grep -v -E 'dbus|portal|bluez|logind|reserve' |
	sed 's/^/  wireplumber: /' | head -5

# 60-vibeos-bluetooth.conf's rule, through WirePlumber's matcher: a Bluetooth microphone below the phone's own
rules=$(spa-json-dump "$src/wireplumber/60-vibeos-bluetooth.conf" 2> /dev/null | python3 -I -c '
import json, sys
print(json.dumps(json.load(sys.stdin)["monitor.bluez.rules"]))')
if [ -z "$rules" ]; then
	echo "FAIL: no monitor.bluez.rules in 60-vibeos-bluetooth.conf"; fail=1
else
	cat > "$t/rules.lua" << EOF
local rules = Json.Raw ([==[$rules]==])
local function prio (name, class)
  local p = JsonUtils.match_rules_update_properties (rules,
    { ["node.name"] = name, ["media.class"] = class, ["priority.session"] = "2010" })
  return p ["priority.session"]
end
print ("loopback " .. tostring (prio ("bluez_input.12_34", "Audio/Source")))
print ("source " .. tostring (prio ("bluez_input.12_34.0", "Audio/Source")))
print ("sink " .. tostring (prio ("bluez_output.12_34.1", "Audio/Sink")))
Core.quit ()
EOF
	out=$(timeout 10 wpexec "$t/rules.lua" 2>&1 | tr '\n' ' ')
	case "$out" in
	*"loopback 100 source 100 sink 2010 "*)
		echo "ok: the rule puts a Bluetooth microphone at 100 and leaves its sink alone ($out)";;
	*) echo "FAIL: the rule through WirePlumber's matcher: $out"; fail=1;;
	esac
fi
exit $fail
