#!/bin/sh
# ucm-record-poco-test.sh STAGE_ROOT: the POCO's call recording in its UCM (poco/ucm-voicecall-record.conf and
# poco/ucm-card-record.conf, which build-device.sh appends to the stage's VoiceCall.conf and POCO X3.conf), read by
# alsa-lib (alsaucm) as a configuration for no card, the way the phone's kernels would have it. STAGE_ROOT: the POCO
# stage's root (poco-stage-016/root). The cards' controls are stood in for: each ControlExists condition becomes a
# string one, true for the controls the kernel in question has; each cset, and each exec (alsa-ucm-conf's card-init
# runs rm and mkdir in /var/lib/alsa), becomes an exec of a stand-in that only logs it; ${CardId} is 0; and the
# folder card-init and ctl-remap keep their files in (cfg-save) is one of the test's own.
#   a kernel with the in-call record and music ports (23surya): the Voice Call verb has "Capture Voice" (hw:N,8,
#   2 channels) and "Play Voice" (hw:N,9, 1 channel), and the fixed boot sequence sets their routes and the record
#   mode, after the call's own routes;
#   one without them (22surya): the verb and its boot sequence are as they were, with no modifier;
#   one without q6voice: no Voice Call verb at all, as before.
# Nothing outside its temporary folder is touched; no card is opened.
set -eu
S=${1:?usage: ucm-record-poco-test.sh STAGE_ROOT}/usr/share/alsa/ucm2
here=$(cd "$(dirname "$0")" && pwd); I=$(dirname "$here")
command -v alsaucm > /dev/null || { echo "no alsaucm (alsa-utils)" >&2; exit 1; }
[ -d /usr/share/alsa/ucm2/lib ] || { echo "no /usr/share/alsa/ucm2/lib (alsa-ucm-conf)" >&2; exit 1; }
t=$(mktemp -d "${TMPDIR:-/tmp}/ucm-record-poco.XXXXXX")
[ -n "${KEEP:-}" ] || trap 'rm -rf "$t"' EXIT
fail=0
ok() { echo "ok: $*"; }
bad() { echo "FAIL: $*"; fail=$((fail + 1)); }

# the stage's files as build-device.sh leaves them
mkdir -p "$t/built/Xiaomi/surya" "$t/built/sm8250"
cp "$S/Xiaomi/surya/HiFi.conf" "$S/Xiaomi/surya/VoiceCall.conf" "$t/built/Xiaomi/surya/"
cp "$S/conf.d/sm8250/POCO X3.conf" "$t/built/sm8250/"
cat "$I/poco/ucm-voicecall-record.conf" >> "$t/built/Xiaomi/surya/VoiceCall.conf"
cat "$I/poco/ucm-card-record.conf" >> "$t/built/sm8250/POCO X3.conf"

# a configuration tree for one kernel: $1 its name, then the controls it has
tree() {
	k=$1; shift
	u=$t/$k/ucm2
	mkdir -p "$u/conf.virt.d" "$u/Xiaomi"
	cp -r /usr/share/alsa/ucm2/lib "$u/lib"
	cp -r "$t/built/Xiaomi/surya" "$u/Xiaomi/"
	cp "$t/built/sm8250/POCO X3.conf" "$u/conf.virt.d/POCO X3.conf"
	printf 'Syntax 4\nUseCasePath.virt {\n\tDirectory "conf.virt.d"\n\tFile "${OpenName}.conf"\n}\n' > "$u/ucm.conf"
	printf '#!/bin/sh\necho "$1" >> "%s"\n' "$t/$k/run" > "$t/$k/cset"
	chmod +x "$t/$k/cset"
	mkdir "$t/$k/lib"
	python3 -I - "$u" "$t/$k" "$@" <<-'PYEOF'
	import pathlib, re, sys
	root, work, have = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]), set(sys.argv[3:])
	n, table = 0, []
	def cmd(m):
	    global n
	    n += 1
	    table.append(f"{n}\t{'' if m.group(1) == 'cset' else 'exec '}{m.group(2)}")
	    return f'exec "{work}/cset {n}"'
	for f in sorted(root.rglob("*.conf")):
	    s = f.read_text()
	    s = re.sub(r"Type ControlExists\s*\n(\s*)Control \"name='([^']*)'\"",
	               lambda m: f'Type String\n{m.group(1)}Haystack "{"yes" if m.group(2) in have else "no"}"\n'
	                         f'{m.group(1)}Needle "yes"', s)
	    s = re.sub(r'\b(cset|exec) "([^"]*)"', cmd, s)
	    s = s.replace("${CardId}", "0")
	    s = re.sub(r'^Define\.LibDir ".*"$', f'Define.LibDir "{work}/lib"', s, flags=re.M)
	    f.write_text(s)
	(work / "csets").write_text("\n".join(table) + "\n")
	PYEOF
}

# alsaucm on the tree, its errors kept: a failure is the test's
ucm() {
	ALSA_CONFIG_UCM2=$t/$k/ucm2 alsaucm -c "POCO X3" "$@" 2> "$t/$k/err" && return
	bad "$k: alsaucm $*: $(cat "$t/$k/err")" >&2
	return 1
}
# the names ucm "list" gives, one line, sorted
names() { ucm list "$1" > "$t/$k/list" && sed -n 's/^ *[0-9]*: //p' "$t/$k/list" | sort | tr '\n' '|'; }
# the csets the fixed boot sequence runs, in order, into $t/$k/fboot (card-init's execs left out)
fboot() {
	: > "$t/$k/run"
	ucm set _fboot "" || return 1
	while read -r i; do awk -F '\t' -v i="$i" '$1 == i { print $2 }' "$t/$k/csets"; done < "$t/$k/run" |
		grep -v '^exec ' > "$t/$k/fboot" || true
	[ -s "$t/$k/run" ] || { bad "$k: the fixed boot sequence did not run"; return 1; }
}

Q6="VoiceMMode1 Capture Mixer TX_CODEC_DMA_TX_3"
REC="MultiMedia4 Mixer INCALL_RECORD_RX"
CALL_BOOT="name='TERT_MI2S_RX Voice Mixer VoiceMMode1' 1
name='VoiceMMode1 Capture Mixer TX_CODEC_DMA_TX_3' 1
name='MultiMedia3 Mixer TX_CODEC_DMA_TX_3' 1
name='VoiceMMode1 TX Topology' 69488"
REC_BOOT="name='MultiMedia4 Mixer INCALL_RECORD_RX' 1
name='VOICE_PLAYBACK_TX Audio Mixer MultiMedia5' 1
name='Voice Record Mode' Stereo"

# 23surya: q6voice and the in-call ports
tree k23 "$Q6" "$REC"
v=$(names _verbs)
[ "$v" = "HiFi|Voice Call|" ] && ok "k23: verbs HiFi, Voice Call" || bad "k23: verbs '$v'"
m=$(names "_modifiers/Voice Call")
[ "$m" = "Capture Voice|Play Voice|" ] && ok "k23: modifiers Capture Voice, Play Voice" || bad "k23: modifiers '$m'"
for v in "CapturePCM/Capture Voice/Voice Call:hw:,8" "CaptureChannels/Capture Voice/Voice Call:2" \
	 "PlaybackPCM/Play Voice/Voice Call:hw:,9" "PlaybackChannels/Play Voice/Voice Call:1"; do
	ucm get "${v%%:*}" > "$t/$k/get" || continue
	got=$(sed 's/^.*=//; s/^_ucm[0-9]*\.//; s/hw:[0-9]*,/hw:,/' "$t/$k/get")
	[ "$got" = "${v#*:}" ] && ok "k23: ${v%%:*} = $got" || bad "k23: ${v%%:*} = '$got', not ${v#*:}"
done
fboot && got=$(cat "$t/$k/fboot") &&
[ "$got" = "$CALL_BOOT
$REC_BOOT" ] && ok "k23: fixed boot: the call's routes, then the record and music routes and the record mode" ||
	bad "k23: fixed boot:
$got"
# HiFi untouched
m=$(names _modifiers/HiFi) && [ -z "$m" ] && ok "k23: HiFi has no modifier" || bad "k23: HiFi modifiers '$m'"

# 22surya: q6voice, no in-call ports
tree k22 "$Q6"
v=$(names _verbs)
[ "$v" = "HiFi|Voice Call|" ] && ok "k22: verbs HiFi, Voice Call" || bad "k22: verbs '$v'"
m=$(names "_modifiers/Voice Call") && [ -z "$m" ] && ok "k22: no modifier" || bad "k22: modifiers '$m'"
fboot && got=$(cat "$t/$k/fboot") && [ "$got" = "$CALL_BOOT" ] && ok "k22: fixed boot: the call's routes alone" || bad "k22: fixed boot:
$got"

# no q6voice
tree k0
v=$(names _verbs)
[ "$v" = "HiFi|" ] && ok "k0: the HiFi verb alone" || bad "k0: verbs '$v'"
fboot && got=$(cat "$t/$k/fboot") && [ -z "$got" ] && ok "k0: no fixed boot sequence" || bad "k0: fixed boot:
$got"

[ $fail = 0 ] && echo "all passed" || { echo "$fail failed"; exit 1; }
