#!/bin/sh
# hexagonrpcd-limit-test.sh: the POCO X3 NFC's ADSP FastRPC servers as its device package changes them (poco/),
# without a phone. systemd-analyze verify loads both hexagonrpcd-adsp-* units (the POCO stage's, below: the files
# build-device.sh requires by sha256) with poco/hexagonrpcd-start-limit.conf as their drop-in, in a root of the
# test's own (the host's units beside it): the drop-in is read, a failed server starts again after 10 s, nothing is
# warned about, and the start limit (five starts in 300 s) is the drop-in's alone (systemd-analyze does not show
# it: the files are read for it). Then poco/surya-sleep-resume, under dash when there is one, against stand-ins for
# systemctl, journalctl, logger, date and sleep: the count cleared before the start, both units' journal from that
# second, and the one line it logs: none when both servers attached, the ENOSPC line (the journal of the failure on
# 2026-12-05), another error's own line. Skipped (77) without systemd-analyze.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
command -v systemd-analyze > /dev/null || { echo "skipped: no systemd-analyze"; exit 77; }
t=$(mktemp -d) || exit 1
trap 'rm -rf "${t:?}"' EXIT
failed=0
check() {
	if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; failed=$((failed + 1)); fi
}
units="hexagonrpcd-adsp-rootpd hexagonrpcd-adsp-sensorspd"

# --- the units: the stage's, as vibeos-device-poco 0.1.6 to 0.1.7+1 ship them
R=$t/root
mkdir -p "$R/usr/lib/systemd" "$R/etc/systemd/system" "$R/usr/local/bin"
cp -a /usr/lib/systemd/system "$R/usr/lib/systemd/"
for pd in rootpd sensorspd; do
	s=; [ $pd = sensorspd ] && s=' -s'
	cat > "$R/etc/systemd/system/hexagonrpcd-adsp-$pd.service" <<UNIT
[Unit]
Description=FastRPC server for the Qualcomm ADSP - $pd (POCO X3 NFC)
Conflicts=suspend.target
Before=suspend.target
# started by the device itself (82-surya-hexagonrpcd.rules), not checked at a fixed point: with the ADSP firmware
# in the initramfs the DSP comes up early but /dev/fastrpc-adsp only appears ~0.25 s after systemd looked for it,
# and a ConditionPathExists then skipped both servers for the whole boot (no compass, accelerometer, light, proximity)
BindsTo=dev-fastrpc\\x2dadsp.device
After=dev-fastrpc\\x2dadsp.device

[Service]
ExecStart=/usr/local/bin/hexagonrpcd -f /dev/fastrpc-adsp -d adsp$s
Restart=always
RestartSec=3
User=fastrpc
Group=fastrpc

[Install]
WantedBy=multi-user.target
UNIT
	# the sha256 build-device.sh requires of the stage's copy
	want=$(sed -n "s#.*hexagonrpcd-adsp-$pd\.service\" | cut -c1-16)\" = \([0-9a-f]\{16\}\) .*#\1#p" "$here/build-device.sh")
	check "hexagonrpcd-adsp-$pd.service is the stage's file build-device.sh requires" \
		"$(sha256sum < "$R/etc/systemd/system/hexagonrpcd-adsp-$pd.service" | cut -c1-16)" "${want:-none in build-device.sh}"
done
printf '#!/bin/sh\nexit 0\n' > "$R/usr/local/bin/hexagonrpcd"; chmod 755 "$R/usr/local/bin/hexagonrpcd"
# the drop-in where build-device.sh installs it
for u in $units; do
	install -D -m 644 "$here/poco/hexagonrpcd-start-limit.conf" "$R/usr/lib/systemd/system/$u.service.d/60-start-limit.conf"
done
for u in $units; do
	SYSTEMD_LOG_LEVEL=debug systemd-analyze verify --root="$R" "$u.service" > "$t/dump-$u.txt" 2>&1 || true
	awk -v u="$u" '$0 ~ "→ Unit " u ".service:" {p = 1; next} p && /→ Unit / {p = 0} p' "$t/dump-$u.txt" > "$t/unit-$u.txt"
	check "$u: the drop-in is read with the unit" \
		"$(grep -c "DropIn Path: .*/$u.service.d/60-start-limit.conf$" "$t/unit-$u.txt" || true)" 1
	check "$u: no other drop-in" "$(grep -c 'DropIn Path:' "$t/unit-$u.txt" || true)" 1
	check "$u: Restart" "$(sed -n 's/^[[:space:]]*Restart: //p' "$t/unit-$u.txt")" on-failure
	check "$u: RestartSec" "$(sed -n 's/^[[:space:]]*RestartSec: //p' "$t/unit-$u.txt")" 10s
done
# shellcheck disable=SC2046 # the unit names
systemd-analyze verify --root="$R" $(for u in $units; do echo "$u.service"; done) > "$t/warn.txt" 2>&1 || true
check "systemd-analyze verify: no warning about either unit" \
	"$(grep -i -E 'hexagonrpcd|start-limit' "$t/warn.txt" | head -n 3 | tr '\n' ' ')" ""
# the start limit: the drop-in's [Unit] sets both (the [Unit] keys; [Service] has an old spelling), nothing else does
sect() {	# FILE SECTION: its KEY=VALUE lines
	awk -v s="[$2]" '/^\[/ {in_s = ($0 == s); next} in_s && /^[A-Za-z]/' "$1"
}
check "the drop-in's [Unit]" "$(sect "$here/poco/hexagonrpcd-start-limit.conf" Unit | tr '\n' ' ')" \
	"StartLimitIntervalSec=300 StartLimitBurst=5 "
check "the drop-in's [Service]" "$(sect "$here/poco/hexagonrpcd-start-limit.conf" Service | tr '\n' ' ')" \
	"Restart=on-failure RestartSec=10 "
check "no other file of the units sets a start limit" \
	"$(grep -l -E '^StartLimit' "$R"/etc/systemd/system/hexagonrpcd-adsp-*.service | wc -l)" 0

# --- surya-sleep-resume, against stand-ins
hook=$here/poco/surya-sleep-resume
sh -n "$hook" && check "surya-sleep-resume parses" ok ok
run=sh; command -v dash > /dev/null && run=dash
mkdir "$t/bin"
cat > "$t/bin/systemctl" <<'EOF'
#!/bin/sh
echo "systemctl $*" >> "$T_CALLS"
exit "${T_SYSTEMCTL_RC:-0}"
EOF
cat > "$t/bin/journalctl" <<'EOF'
#!/bin/sh
echo "journalctl $*" >> "$T_CALLS"
cat "$T_JOURNAL"
EOF
cat > "$t/bin/logger" <<'EOF'
#!/bin/sh
echo "$*" >> "$T_LOG"
EOF
cat > "$t/bin/sleep" <<'EOF'
#!/bin/sh
echo "sleep $*" >> "$T_CALLS"
EOF
cat > "$t/bin/date" <<'EOF'
#!/bin/sh
[ "$*" = +%s ] && { echo 1764921600; exit 0; }
exec /usr/bin/date "$@"
EOF
chmod 755 "$t/bin/"*
hook_case() {	# NAME JOURNAL-FILE [SYSTEMCTL-RC]: runs the hook; $t/NAME.calls, $t/NAME.log, its exit status
	: > "$t/$1.calls"; : > "$t/$1.log"
	rc=0
	env -i PATH="$t/bin:/usr/bin:/bin" T_CALLS="$t/$1.calls" T_LOG="$t/$1.log" T_JOURNAL="$2" \
		T_SYSTEMCTL_RC="${3:-0}" "$run" "$hook" > "$t/$1.out" 2>&1 || rc=$?
	check "$1: exit status" "$rc" 0
	check "$1: nothing on stdout or stderr" "$(cat "$t/$1.out")" ""
}
# both servers up: their start lines only
printf 'Starting /usr/local/bin/hexagonrpcd (INIT_ATTACH) on /dev/fastrpc-adsp\nStarting /usr/local/bin/hexagonrpcd (INIT_ATTACH_SNS) on /dev/fastrpc-adsp\n' \
	> "$t/journal-up"
hook_case attached "$t/journal-up"
check "attached: no line" "$(cat "$t/attached.log")" ""
exp_calls="systemctl reset-failed hexagonrpcd-adsp-rootpd.service hexagonrpcd-adsp-sensorspd.service
systemctl --no-block start hexagonrpcd-adsp-rootpd.service hexagonrpcd-adsp-sensorspd.service
sleep 3
journalctl -q -o cat --since @1764921600 -u hexagonrpcd-adsp-rootpd.service -u hexagonrpcd-adsp-sensorspd.service"
check "attached: the count cleared, the start, 3 s, both units' journal from the start's second" \
	"$(cat "$t/attached.calls")" "$exp_calls"
# 2026-12-05 09:00: both servers, the start and the first restart (journalctl -o cat: the messages alone)
cat > "$t/journal-enospc" <<'EOF'
Started hexagonrpcd-adsp-rootpd.service - FastRPC server for the Qualcomm ADSP - rootpd (POCO X3 NFC).
Started hexagonrpcd-adsp-sensorspd.service - FastRPC server for the Qualcomm ADSP - sensorspd (POCO X3 NFC).
Could not attach to FastRPC node: No space left on device
Starting /usr/local/bin/hexagonrpcd (INIT_ATTACH) on /dev/fastrpc-adsp
hexagonrpcd-adsp-rootpd.service: Main process exited, code=exited, status=4/NOPERMISSION
Could not attach to FastRPC node: No space left on device
Starting /usr/local/bin/hexagonrpcd (INIT_ATTACH_SNS) on /dev/fastrpc-adsp
hexagonrpcd-adsp-sensorspd.service: Main process exited, code=exited, status=4/NOPERMISSION
EOF
hook_case enospc "$t/journal-enospc"
check "enospc: one line, the reboot named" "$(cat "$t/enospc.log")" \
	"-t surya-sleep-resume -p daemon.err sensors unavailable until reboot: fastrpc attach failed (ENOSPC)"
check "enospc: the same calls" "$(cat "$t/enospc.calls")" "$exp_calls"
printf 'Could not attach to FastRPC node: No such device\nStarting /usr/local/bin/hexagonrpcd (INIT_ATTACH) on /dev/fastrpc-adsp\n' \
	> "$t/journal-other"
hook_case other "$t/journal-other"
check "another error: its own line, no reboot named" "$(cat "$t/other.log")" \
	"-t surya-sleep-resume -p daemon.err sensors unavailable: fastrpc attach failed (No such device)"
# systemctl failing (a unit not loaded, say) does not stop the hook, nor the journal read
hook_case refused "$t/journal-enospc" 1
check "systemctl failing: the journal is read all the same" "$(tail -n 1 "$t/refused.calls" | cut -d' ' -f1)" journalctl
check "systemctl failing: the line" "$(cat "$t/refused.log")" \
	"-t surya-sleep-resume -p daemon.err sensors unavailable until reboot: fastrpc attach failed (ENOSPC)"
# the units the hook starts are the units the drop-in goes to (build-device.sh's loop)
bd_units=$(sed -n 's/^[[:space:]]*for u in \(hexagonrpcd-adsp-[a-z]* hexagonrpcd-adsp-[a-z]*\); do$/\1/p' "$here/build-device.sh")
check "the hook's units are build-device.sh's" "$(sed -n 's/^units="\(.*\)"$/\1/p' "$hook")" \
	"$(for u in $bd_units; do printf '%s.service ' "$u"; done | sed 's/ $//')"

[ "$failed" = 0 ] && echo "all passed" || echo "$failed failed"
exit "$failed"
