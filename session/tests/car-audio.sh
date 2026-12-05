#!/bin/sh
# The car's sound, as on Android, in this machine's PipeWire, its PulseAudio server and WirePlumber, on a bus and a
# runtime directory of their own, with no hardware: call-routing.lua, ducking.lua and 60-vibeos-web-volume.conf
# (wireplumber/), with the sandbox's WirePlumber script beside them (../sandbox/data, when it is there). Null sinks
# and SPA's test sources stand in for the phone's loudspeaker and microphone and for a Bluetooth device's sinks and
# sources as PipeWire and WirePlumber make them; the apps are GStreamer pipelines the way the apps build theirs
# (pulsesink and pulsesrc, their roles and client names):
#   Vibe listening and answering (media.role "Assistant") and its hold through a conversation (vibeos.voice.hold),
#   Dictate's typing (no role), Navi's directions (media.role "Navigation"), music (role "music"), and the browser's
#   web process as WebKit runs it: in bubblewrap with a /.flatpak-info that names the app, autoaudiosink's pulsesink
#   with the role "video", so pipewire-pulse labels it a sandboxed app. Where bwrap cannot make its namespaces (in a
#   chroot), the browser is a pw-cat client labelled as pipewire-pulse labels the web process (pipewire.client.access
#   flatpak, the app id vibeos.Browser: sandbox/tests/wireplumber-rig.sh's way), playing with the role pipewire-pulse
#   gives "video" (Movie). A call is an app's pw-cat pair (Communication), the modem's bridge a Communication capture
#   of its own.
# For each device: a car with both profiles (hands-free and media), a car with the hands-free profile only, a
# headset, none. Checked: where each stream is linked; that the directions turn the music down (not off) and back up,
# and that the turned-down level is never stored; that the assistant's capture is what makes WirePlumber switch the
# device to its hands-free profile (autoswitch's own log line: the switch itself needs a real device, so the test
# then swaps the stand-in's sinks as PipeWire would) and that its profile is restored once Vibe is done; that a call
# keeps Vibe on the phone and fails its hold; that a web page's stream starts at its own volume, not at a level stored
# for the browser, and leaves none stored. $1: the session project's source directory, $2 the sandbox's (default
# $1/../sandbox). Skipped (77) without PipeWire's tools, pipewire-pulse or GStreamer's PulseAudio plugin here.
# CAR_AUDIO_KEEP=DIR keeps the logs; CAR_AUDIO_GST_REGISTRY=FILE keeps GStreamer's registry between runs.
set -u
src=$1
sandbox=${2:-$src/../sandbox}
# under qemu-user (the arm64 package build on a PC: VIBEOS_TEST_EMULATED, or qemu's made-up /proc/cpuinfo, whose CPU
# implementer is 0x00) each GStreamer app takes seconds to start, and the run about 15 minutes: there only when asked
# for, with CAR_AUDIO_EMULATED=1
if [ -z "${CAR_AUDIO_EMULATED:-}" ] && { [ -n "${VIBEOS_TEST_EMULATED:-}" ] ||
		grep -q '^CPU implementer[[:space:]]*: 0x00$' /proc/cpuinfo 2> /dev/null; }; then
	echo "skipped: emulated (CAR_AUDIO_EMULATED=1 runs it)"; exit 77
fi
for b in pipewire pipewire-pulse wireplumber pw-cli pw-cat pw-dump pw-metadata python3; do
	command -v "$b" > /dev/null || { echo "skipped: no $b here"; exit 77; }
done
if [ -z "${CAR_AUDIO_BUS:-}" ] && command -v dbus-run-session > /dev/null; then
	CAR_AUDIO_BUS=1 exec dbus-run-session -- sh "$0" "$@"
fi
t=$(mktemp -d)
pids=
cleanup() {
	[ -n "${CAR_AUDIO_KEEP:-}" ] && pw-dump > "$t/pw-dump.json" 2> /dev/null
	for p in $pids; do kill "$p" 2> /dev/null; done
	for p in $pids; do wait "$p" 2> /dev/null; done
	[ -n "${CAR_AUDIO_KEEP:-}" ] && cp "$t"/*.log "$t/pw-dump.json" "$CAR_AUDIO_KEEP/" 2> /dev/null
	[ -n "${CAR_AUDIO_KEEP:-}" ] && cp "$t/state/wireplumber/stream-properties" "$CAR_AUDIO_KEEP/" 2> /dev/null
	rm -rf "$t"
}
trap cleanup EXIT
fail=0
mkdir -m 700 "$t/run" && mkdir -p "$t/config/wireplumber/wireplumber.conf.d" "$t/data/wireplumber/scripts/vibeos" \
	"$t/config/pipewire/pipewire-pulse.conf.d" "$t/home" "$t/state" "$t/apps"
cp "$src/wireplumber/60-vibeos-bluetooth.conf" "$src/wireplumber/60-vibeos-web-volume.conf" \
	"$src/wireplumber/61-vibeos-call-routing.conf" "$t/config/wireplumber/wireplumber.conf.d/"
# levels WirePlumber stored before: the browser's at 5% as the S10e had it (60-vibeos-web-volume.conf: not given to
# a page), another app's at half (given back as ever)
mkdir -p "$t/state/wireplumber"
cat > "$t/state/wireplumber/stream-properties" << 'EOF'
[stream-properties]
Output/Audio:application.name:vibeos-browser={"mute":false, "channelMap":["MONO"], "channelVolumes":[0.050002]}
Output/Audio:application.name:Clock={"mute":false, "channelMap":["MONO"], "channelVolumes":[0.500000]}
EOF
cp "$src/wireplumber/scripts/vibeos/call-routing.lua" "$src/wireplumber/scripts/vibeos/ducking.lua" \
	"$t/data/wireplumber/scripts/vibeos/"
if [ -f "$sandbox/data/sandbox-access.lua" ]; then
	cp "$sandbox/data/60-vibeos-sandbox.conf" "$t/config/wireplumber/wireplumber.conf.d/"
	cp "$sandbox/data/sandbox-access.lua" "$t/data/wireplumber/scripts/vibeos/"
	cp "$sandbox/data/60-vibeos-sandbox-pulse.conf" "$t/config/pipewire/pipewire-pulse.conf.d/60-vibeos-sandbox.conf"
fi
# SPA's test source, for the sources' stand-ins (node () below)
mkdir -p "$t/config/pipewire/pipewire.conf.d"
cat > "$t/config/pipewire/pipewire.conf.d/99-test.conf" << 'EOF'
context.spa-libs = {
  audiotestsrc = audiotestsrc/libspa-audiotestsrc
}
EOF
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
# an app: a GStreamer pipeline as the apps make theirs. MODE (play, record) CLIENT (its client-name) PROPS (its
# stream-properties, a GstStructure's fields: strings, (string)true for a word GStreamer would read as a boolean, as
# pulsesink hands only strings on)
cat > "$t/gst.py" << 'EOF'
import signal, sys
import gi
gi.require_version("Gst", "1.0")
from gi.repository import GLib, Gst
Gst.init(None)
mode, client, props = sys.argv[1:4]
props = '"props,%s"' % props
if mode == "play":
    desc = ("audiotestsrc wave=silence is-live=true ! audio/x-raw,rate=48000,channels=1 ! "
            "pulsesink client-name=%s stream-properties=%s" % (client, props))
else:
    desc = "pulsesrc client-name=%s stream-properties=%s ! fakesink sync=false" % (client, props)
pipeline = Gst.parse_launch(desc)
loop = GLib.MainLoop()
status = [0]
def message(bus, m):
    if m.type == Gst.MessageType.ERROR:
        print("error:", m.parse_error()[0].message, flush=True)
        status[0] = 1
        loop.quit()
bus = pipeline.get_bus()
bus.add_signal_watch()
bus.connect("message", message)
GLib.unix_signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
pipeline.set_state(Gst.State.PLAYING)
print("started", flush=True)
loop.run()
pipeline.set_state(Gst.State.NULL)
sys.exit(status[0])
EOF
export HOME="$t/home" XDG_RUNTIME_DIR="$t/run" XDG_CONFIG_HOME="$t/config" XDG_DATA_HOME="$t/data" \
	XDG_STATE_HOME="$t/state" PIPEWIRE_RUNTIME_DIR="$t/run" PULSE_SERVER="unix:$t/run/pulse/native" \
	GST_REGISTRY_1_0="${CAR_AUDIO_GST_REGISTRY:-$t/gst-registry.bin}"
unset PIPEWIRE_REMOTE DISPLAY WAYLAND_DISPLAY PULSE_RUNTIME_PATH
# autoswitch's lines are info (s-device), and so are the scripts' own
export WIREPLUMBER_DEBUG="${CAR_AUDIO_DEBUG:-N,s-device:I,s-vibeos-calls:I,s-vibeos-duck:I}"
export GIO_USE_VFS=local
python3 -I -c '
import gi, sys
gi.require_version("Gst", "1.0")
from gi.repository import Gst
Gst.init(None)
sys.exit(0 if all(Gst.ElementFactory.find(e) for e in ("pulsesink", "pulsesrc", "audiotestsrc", "fakesink")) else 1)
' 2> /dev/null || { echo "skipped: no GStreamer with its PulseAudio plugin for python3 here"; exit 77; }

pipewire > "$t/pipewire.log" 2>&1 & pids="$pids $!"
for i in $(seq 50); do [ -S "$t/run/pipewire-0" ] && break; sleep 0.1; done
pipewire-pulse > "$t/pipewire-pulse.log" 2>&1 & pids="$pids $!"
wireplumber > "$t/wireplumber.log" 2>&1 & pids="$pids $!"
for i in $(seq 100); do pw-dump 2> /dev/null | grep -q '"metadata.name": "default"' && break; sleep 0.1; done
for i in $(seq 100); do [ -S "$t/run/pulse/native" ] && break; sleep 0.1; done
sleep 1

# NAME CLASS PROPS...: a node that stays after pw-cli. A sink is a null sink; a source is SPA's test source, which has
# output ports and runs once linked (a null sink posing as a source fails its format and never runs, and autoswitch
# switches a device only for a loopback source that runs)
node() {
	n=$1 c=$2; shift 2
	case $c in
	Audio/Source) f="audiotestsrc node.param.Props = { live = false volume = 0.0 }" ;;
	*) f=support.null-audio-sink ;;
	esac
	pw-cli create-node adapter "{ factory.name = $f node.name = $n media.class = $c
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

# a Bluetooth device as WirePlumber's monitor makes it: DEV (its name) ID (device.id), a sink and a source each in the
# profile it has now, and with a hands-free profile the loopback source autoswitch watches (at 100, as
# 60-vibeos-bluetooth.conf puts it)
media_profile() {	# DEV ID
	node "bluez_output.$1.1" Audio/Sink device.api = bluez5 device.id = "$2" api.bluez5.profile = a2dp-sink \
		priority.session = 1010
}
hands_free_profile() {	# DEV ID
	node "bluez_output.$1.1" Audio/Sink device.api = bluez5 device.id = "$2" api.bluez5.profile = headset-head-unit \
		device.intended-roles = '"[ Communication ]"' priority.session = 1010
	node "bluez_input.$1.0" Audio/Source device.api = bluez5 device.id = "$2" \
		api.bluez5.profile = headset-head-unit priority.session = 100
}
loopback() {	# DEV ID
	node "bluez_input.$1" Audio/Source device.api = bluez5 bluez5.loopback = true device.id = "$2" \
		priority.session = 100
}
profile_off() { gone "bluez_input.$1.0"; gone "bluez_output.$1.1"; }	# DEV
connect() {	# KIND (car, hfp-car, headset)
	case $1 in
	car) media_profile car 4242; loopback car 4242 ;;
	hfp-car) hands_free_profile hfp 4343; loopback hfp 4343 ;;
	headset) media_profile hs 4444; loopback hs 4444 ;;
	esac
}
disconnect() {	# KIND
	case $1 in
	car) profile_off car; gone bluez_input.car ;;
	hfp-car) profile_off hfp; gone bluez_input.hfp ;;
	headset) profile_off hs; gone bluez_input.hs ;;
	esac
}

# APP PROPS: an app of pw-cat streams, its client's properties as its context.properties give them
app() {
	for c in client client-rt; do
		mkdir -p "$t/apps/$1/pipewire/$c.conf.d"
		printf 'context.properties = { %s }\n' "$2" > "$t/apps/$1/pipewire/$c.conf.d/50-app.conf"
	done
}
pwplay() {	# STREAM APP [STREAM-PROPS]
	XDG_CONFIG_HOME="$t/apps/$2" pw-cat --playback --raw --rate 48000 --channels 1 --format s16 \
		--properties "{ node.name = $1 ${3:-} }" /dev/zero > /dev/null 2>&1 & pids="$pids $!"
	eval "pid_$(echo "$1" | tr - _)=$!"
}
pwrecord() {	# STREAM APP [STREAM-PROPS]
	XDG_CONFIG_HOME="$t/apps/$2" pw-cat --record --raw --rate 48000 --channels 1 --format s16 \
		--properties "{ node.name = $1 ${3:-} }" /dev/null > /dev/null 2>&1 & pids="$pids $!"
	eval "pid_$(echo "$1" | tr - _)=$!"
}
gst() {	# STREAM MODE CLIENT [PROPS]: a GStreamer app's stream, called STREAM (its test.name) here
	python3 -I "$t/gst.py" "$2" "$3" "test.name=$1${4:+,$4}" > "$t/$1.log" 2>&1 & pids="$pids $!"
	eval "pid_$(echo "$1" | tr - _)=$!"
}
# the browser's web process as WebKit starts it (BubblewrapLauncher: a /.flatpak-info with the app's id, the
# PulseAudio socket bound in), playing as autoaudiosink's pulsesink does (WebKit's role: "video" or "music")
printf '[Application]\nname=vibeos.Browser\n' > "$t/flatpak-info"
sandboxed=no
if command -v bwrap > /dev/null && bwrap --tmpfs / --ro-bind /usr /usr --symlink usr/bin /bin --symlink usr/lib /lib \
		$( [ -d /lib64 ] && echo --symlink usr/lib64 /lib64 ) --proc /proc --dev /dev \
		--ro-bind-data 3 /.flatpak-info -- /bin/sh -c 'test -f /.flatpak-info' 3< "$t/flatpak-info" 2> /dev/null; then
	sandboxed=yes
fi
browser() {	# STREAM
	if [ $sandboxed = yes ]; then
		bwrap --tmpfs / --ro-bind /usr /usr --symlink usr/bin /bin --symlink usr/lib /lib \
			$( [ -d /lib64 ] && echo --symlink usr/lib64 /lib64 ) --ro-bind /etc /etc --proc /proc --dev /dev \
			--bind "$t" "$t" --bind "$(dirname "$GST_REGISTRY_1_0")" "$(dirname "$GST_REGISTRY_1_0")" \
			--ro-bind-data 3 /.flatpak-info -- \
			python3 -I "$t/gst.py" play Browser "test.name=$1,media.role=video" 3< "$t/flatpak-info" \
			> "$t/$1.log" 2>&1 & pids="$pids $!"
		eval "pid_$(echo "$1" | tr - _)=$!"
	else
		pwplay "$1" browser "media.role = Movie test.name = $1"
	fi
}
stop() { eval "kill \$pid_$(echo "$1" | tr - _) 2> /dev/null"; }
exited() { eval "! kill -0 \$pid_$(echo "$1" | tr - _) 2> /dev/null"; }

# the graph: each stream (test.name, else node.name) and the node it is linked to; a stream's volume (Props) and
# properties (its client's where the node has none)
graph() {
	pw-dump 2> /dev/null | python3 -I -c '
import json, sys
objs = json.load(sys.stdin)
what, name = sys.argv[1], sys.argv[2:]
nodes = {o["id"]: o for o in objs if o.get("type") == "PipeWire:Interface:Node"}
def props(o): return (o.get("info") or {}).get("props") or {}
def called(o): p = props(o); return p.get("test.name") or p.get("node.name")
if what == "links":
    for o in objs:
        if o.get("type") == "PipeWire:Interface:Link":
            i = o.get("info") or {}
            a, b = nodes.get(i.get("output-node-id")), nodes.get(i.get("input-node-id"))
            if a and b:
                print(f"{called(a)} -> {called(b)}")
                print(f"{called(b)} <- {called(a)}")
else:
    for o in nodes.values():
        if called(o) == name[0]:
            ps = ((o.get("info") or {}).get("params") or {}).get("Props") or [{}]
            if what == "volume":
                print(round(ps[0].get("volume", 1.0), 2))
            elif what == "level":     # the level the app and the user set: its channel volumes
                print(round((ps[0].get("channelVolumes") or [1.0])[0], 2))
            else:
                # the node props, else the client props (pipewire.access and the app id are on the client)
                client = next((c for c in objs if c.get("id") == props(o).get("client.id")), {})
                print(props(o).get(name[1], props(client).get(name[1])))
            break' "$@"
}
links() { graph links | sort -u; }
peer_of() { links | sed -n "s/^$1 [-<][->] //p" | sort -u | tr '\n' ' '; }
# STREAM PEER: up to 20 s for STREAM to be linked to PEER only (the GStreamer apps start slowly under emulation)
wait_peer() {
	i=0
	while [ $i -lt 40 ]; do [ "$(peer_of "$1")" = "$2 " ] && return 0; sleep 0.5; i=$((i + 1)); done
	return 1
}
expect() {	# STREAM PEER WHAT
	wait_peer "$1" "$2"
	got=$(peer_of "$1")
	if [ "$got" = "$2 " ]; then
		echo "ok: $3 ($1 with $2)"
	else
		echo "FAIL: $3: $1 is with ${got:-nothing}, not $2"; fail=1
	fi
}
expect_volume() {	# STREAM VOLUME WHAT [level]
	i=0
	while [ $i -lt 20 ]; do [ "$(graph "${4:-volume}" "$1")" = "$2" ] && break; sleep 0.25; i=$((i + 1)); done
	got=$(graph "${4:-volume}" "$1")
	if [ "$got" = "$2" ]; then echo "ok: $3 ($1 at $2)"; else echo "FAIL: $3: $1 at ${got:-?}, not $2"; fail=1; fi
}
count() { grep -c "$1" "$t/wireplumber.log"; }
expect_more() {	# TEXT THAN WHAT: TEXT logged more than THAN times, within 12 s
	i=0
	while [ $i -lt 24 ]; do [ "$(count "$1")" -gt "$2" ] && break; sleep 0.5; i=$((i + 1)); done
	n=$(count "$1")
	if [ "$n" -gt "$2" ]; then echo "ok: $3 (\"$1\")"; else echo "FAIL: $3: no \"$1\""; fail=1; fi
}
settle() { sleep 1.5; }

app chat 'application.process.id = 7001 application.name = chat'
app modem 'application.process.id = 7002 application.name = exynos-callaudio-bt'
app browser 'application.process.id = 7003 application.name = Browser pipewire.client.access = flatpak
	pipewire.access.portal.app_id = vibeos.Browser'

# what pipewire-pulse makes of the apps' roles and of the browser's sandbox (a first stream of each, on the phone)
gst probe-navi play Navi media.role=Navigation
gst probe-vibe record Dictate media.role=Assistant
browser probe-browser
wait_peer probe-navi test-speaker; wait_peer probe-vibe test-mic; wait_peer probe-browser test-speaker
echo "info: the roles as PipeWire has them: Navi $(graph prop probe-navi media.role), Vibe $(graph prop probe-vibe \
media.role), the browser $(graph prop probe-browser media.role) (sandboxed: $sandboxed, labelled \
$(graph prop probe-browser pipewire.access) $(graph prop probe-browser pipewire.access.portal.app_id))"
[ "$(graph prop probe-navi media.role)" = Navigation ] && [ "$(graph prop probe-vibe media.role)" = Assistant ] &&
	echo "ok: the roles arrive as the apps give them" ||
	{ echo "FAIL: the roles: Navi $(graph prop probe-navi media.role), Vibe $(graph prop probe-vibe media.role)"; fail=1; }
if true; then
	[ "$(graph prop probe-browser pipewire.access)" = flatpak ] &&
		echo "ok: the browser's web process is a sandboxed app to PipeWire (pipewire.access flatpak)" ||
		{ echo "FAIL: the browser's web process is not labelled a sandboxed app"; fail=1; }
fi
stop probe-navi; stop probe-vibe; stop probe-browser

# a page's volume is the page's (60-vibeos-web-volume.conf): the web process's stream starts at full, not at the 5%
# stored for the browser before (the rule wins over the stored entry, which stays as it is); the rule is the web
# process's only: a stream of another program under the browser's name, and another app, get their stored levels as
# ever. The volume keys (the output device's volume) and a change to the page's own stream still work, and that
# change is not kept. The web process is a copy of python3 called WebKitWebProcess, as libpulse names a program.
mkdir -p "$t/bin" && cp "$(readlink -f "$(command -v python3)")" "$t/bin/WebKitWebProcess"
"$t/bin/WebKitWebProcess" -I "$t/gst.py" play vibeos-browser 'test.name=web-page,media.role=video' \
	> "$t/web-page.log" 2>&1 & pids="$pids $!"; pid_web_page=$!
gst browser-other play vibeos-browser 'media.role=music'
gst other-app play Clock 'media.role=alarm'
wait_peer web-page test-speaker; wait_peer browser-other test-speaker; wait_peer other-app test-speaker
echo "info: the web process as PipeWire has it: $(graph prop web-page application.process.binary)"
expect_volume web-page 1.0 "a web page's sound at its own volume, not at the browser's stored 5%" level
expect_volume browser-other 0.05 "another program under the browser's name: its stored level given back" level
expect_volume other-app 0.5 "another app's stored level given back" level
# (wpctl's volume is a slider's, cubic: 0.5 sets 0.125, 0.7 sets 0.343)
wpctl set-volume @DEFAULT_AUDIO_SINK@ 0.5 > /dev/null 2>&1
expect_volume test-speaker 0.12 "the volume keys: the output's volume set while a page plays" level
wpctl set-volume @DEFAULT_AUDIO_SINK@ 1.0 > /dev/null 2>&1
wpctl set-volume "$(graph prop web-page object.id)" 0.7 > /dev/null 2>&1
expect_volume web-page 0.34 "the page's own stream turned down" level
stop web-page; stop browser-other; stop other-app
sleep 2
if grep -q 'vibeos-browser={[^}]*0\.050002' "$t/state/wireplumber/stream-properties" &&
		! grep -q '0\.34' "$t/state/wireplumber/stream-properties"; then
	echo "ok: the page's level not kept, the stored entry left as it was"
else
	echo "FAIL: the stored levels changed:"; grep -E 'browser|0\.34' "$t/state/wireplumber/stream-properties"; fail=1
fi

hf_sink() { case $1 in car) echo bluez_output.car.1 ;; hfp-car) echo bluez_output.hfp.1 ;; headset) echo bluez_output.hs.1 ;; esac; }
hf_loop() { case $1 in car) echo bluez_input.car ;; hfp-car) echo bluez_input.hfp ;; headset) echo bluez_input.hs ;; esac; }
hf_dev() { case $1 in car) echo car ;; hfp-car) echo hfp ;; headset) echo hs ;; esac; }
hf_id() { case $1 in car) echo 4242 ;; hfp-car) echo 4343 ;; headset) echo 4444 ;; esac; }

# KIND: one device (or none) through every case
scenario() {
	k=$1
	echo "== $k"
	[ "$k" = none ] || connect "$k"
	settle
	if [ "$k" = none ]; then sink=test-speaker loop=test-mic; else sink=$(hf_sink "$k") loop=$(hf_loop "$k"); fi
	# the default sink: the device's media sink where it has one, as WirePlumber chooses it
	default=$(pw-metadata -n default 0 default.audio.sink 2> /dev/null | sed -n "s/.*value:'{\"name\":\"\([^\"]*\)\"}'.*/\1/p")

	# music, then a direction over it, then the browser
	gst "music-$k" play Music media.role=music
	expect "music-$k" "$default" "$k: the music where the default sink is"
	gst "navi-$k" play Navi media.role=Navigation
	expect "navi-$k" "$sink" "$k: the direction on $( [ "$k" = none ] && echo "the loudspeaker" || echo "the device")"
	expect_volume "music-$k" 0.2 "$k: the music turned down under the direction"
	stop "navi-$k"
	sleep 1
	expect_volume "music-$k" 1.0 "$k: the music back up after it"
	exited "music-$k" && { echo "FAIL: $k: the music stopped"; fail=1; }
	browser "browser-$k"
	expect "browser-$k" "$default" "$k: the browser where the default sink is, as any media"
	stop "browser-$k"

	# Dictate's typing: the phone's microphone
	gst "dictate-$k" record Dictate
	expect "dictate-$k" test-mic "$k: Dictate's typing on the phone's microphone"
	stop "dictate-$k"

	# Vibe: its hold for the conversation, its turn (listening), its answer
	switches=$(count "Triggering profile switch on device $(hf_id "$k")")
	restores=$(count "Triggering profile restore on device $(hf_id "$k")")
	gst "hold-$k" record Vibe 'media.role=Assistant,vibeos.voice.hold=(string)true'
	gst "vibe-listen-$k" record Dictate media.role=Assistant
	if [ "$k" = none ]; then
		expect "vibe-listen-$k" test-mic "$k: Vibe listens on the phone's microphone"
		i=0; while [ $i -lt 30 ] && ! exited "hold-$k"; do sleep 0.5; i=$((i + 1)); done
		exited "hold-$k" && echo "ok: $k: no hands-free device: Vibe's hold fails at once, nothing held" ||
			{ echo "FAIL: $k: Vibe's hold is still there with no hands-free device ($(peer_of "hold-$k"))"; fail=1; }
	else
		expect "hold-$k" "$loop" "$k: Vibe's hold on the device's hands-free microphone"
		expect "vibe-listen-$k" "$loop" "$k: Vibe listens through the device's microphone"
		expect_more "Triggering profile switch on device $(hf_id "$k")" "$switches" \
			"$k: the hands-free profile asked for (autoswitch)"
		expect_volume "music-$k" 0.2 "$k: the music turned down while Vibe is at it"
		# the switch, as PipeWire makes it on a real device: the media sink goes, the hands-free one comes
		if [ "$k" != hfp-car ]; then
			profile_off "$(hf_dev "$k")"; hands_free_profile "$(hf_dev "$k")" "$(hf_id "$k")"
		fi
		# from here on: the turn over, then the answer, then the hold's end. (Taking the hold may have asked for
		# a restore just before its link counted, the switch cancelling it at once: that is before here.)
		sleep 1
		restores=$(count "Triggering profile restore on device $(hf_id "$k")")
	fi
	stop "vibe-listen-$k"
	gst "vibe-talk-$k" play Dictate media.role=Assistant
	expect "vibe-talk-$k" "$sink" "$k: Vibe answers on $( [ "$k" = none ] && echo "the loudspeaker" || echo "the device's hands-free sink")"
	[ "$k" = none ] && expect_volume "music-$k" 0.2 "$k: the music turned down while Vibe answers"
	stop "vibe-talk-$k"
	if [ "$k" != none ]; then
		# between the turns (no turn listening, no answer) the hold keeps the hands-free profile: autoswitch is
		# not asked to restore the media profile
		sleep 1
		! exited "hold-$k" && [ "$(peer_of "hold-$k")" = "$loop " ] &&
			[ "$(count "Triggering profile restore on device $(hf_id "$k")")" = "$restores" ] &&
			echo "ok: $k: between the turns the hold keeps the hands-free profile" ||
			{ echo "FAIL: $k: between the turns the hands-free profile was let go"; fail=1; }
		# Vibe done: the hold goes, the device has its media profile back a few seconds later
		stop "hold-$k"
		expect_more "Triggering profile restore on device $(hf_id "$k")" "$restores" \
			"$k: the media profile asked back once Vibe is done (autoswitch)"
		if [ "$k" != hfp-car ]; then
			profile_off "$(hf_dev "$k")"; media_profile "$(hf_dev "$k")" "$(hf_id "$k")"
		fi
	fi
	sleep 1
	expect_volume "music-$k" 1.0 "$k: the music back up after Vibe"

	# Vibe while a call is on: the call wins (an app's call on the device; Vibe on the phone, its hold failed)
	pwplay "call-play-$k" chat 'media.role = Communication'
	pwrecord "call-rec-$k" chat
	settle
	expect "call-rec-$k" "$loop" "$k: the call's capture $( [ "$k" = none ] && echo "on the phone" || echo "on the device")"
	gst "hold-call-$k" record Vibe 'media.role=Assistant,vibeos.voice.hold=(string)true'
	gst "vibe-call-$k" record Dictate media.role=Assistant
	gst "vibe-call-talk-$k" play Dictate media.role=Assistant
	expect "vibe-call-$k" test-mic "$k: in a call, Vibe listens on the phone's microphone"
	expect "vibe-call-talk-$k" test-speaker "$k: in a call, Vibe answers on the loudspeaker"
	i=0; while [ $i -lt 30 ] && ! exited "hold-call-$k"; do sleep 0.5; i=$((i + 1)); done
	exited "hold-call-$k" && echo "ok: $k: in a call, Vibe's hold fails" ||
		{ echo "FAIL: $k: in a call, Vibe's hold is with $(peer_of "hold-call-$k")"; fail=1; }
	expect "call-rec-$k" "$loop" "$k: the call keeps its capture"
	stop "vibe-call-$k"; stop "vibe-call-talk-$k"; stop "call-rec-$k"; stop "call-play-$k"
	settle

	# the modem's call (its bridge records with the Communication role): Vibe on the phone too
	if [ "$k" != none ]; then
		pwrecord "modem-rec-$k" modem "media.role = Communication target.object = $loop"
		settle
		gst "vibe-modem-$k" record Dictate media.role=Assistant
		expect "vibe-modem-$k" test-mic "$k: in a modem call, Vibe listens on the phone's microphone"
		stop "vibe-modem-$k"; stop "modem-rec-$k"
		settle
	fi

	# a direction with the user's own pick of the loudspeaker in Settings (the configured default)
	if [ "$k" != none ]; then
		pw-metadata 0 default.configured.audio.sink '{ "name": "test-speaker" }' Spa:String:JSON > /dev/null
		settle
		expect "music-$k" test-speaker "$k: the loudspeaker picked: the music on it"
		gst "navi-picked-$k" play Navi media.role=Navigation
		expect "navi-picked-$k" "$sink" "$k: the loudspeaker picked: the direction still on the device"
		stop "navi-picked-$k"
		pw-metadata -d 0 default.configured.audio.sink > /dev/null
	fi
	stop "music-$k"
	[ "$k" = none ] || disconnect "$k"
	settle
}

scenario car
scenario hfp-car
scenario headset
scenario none

grep -c 'vibeos: assistant audio: the assistant on the hands-free device' "$t/wireplumber.log" |
	sed 's/^/info: journal lines for the assistant on a device: /'
# never a turned-down level stored as an app's volume
if grep -q -E '"volume": ?0\.(1|2)[0-9]*[,}]|volume=0\.(1|2)' "$t/state/wireplumber/stream-properties" 2> /dev/null; then
	echo "FAIL: a turned-down level was stored:"; grep -E 'volume' "$t/state/wireplumber/stream-properties" | head -3
	fail=1
else
	echo "ok: no turned-down level stored"
fi
grep -E '^E |vibeos/(call-routing|ducking).lua.*(error|attempt)' "$t/wireplumber.log" |
	grep -v -E 'dbus|portal|bluez|logind|reserve|Device with id' | sed 's/^/  wireplumber: /' | head -5
exit $fail
