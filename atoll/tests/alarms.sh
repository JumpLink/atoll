#!/bin/sh
# atoll-migrate-alarms: VibeOS Clock's alarms.ini appended to the org.gnome.clocks
# key once (stamp under ~/.local/state/atoll), against a fixture clocks schema
# and a stub systemctl (no user manager on a build host or in a container, and
# the stop of a unit that is not loaded is exit 5). Also the files that keep
# vibeos-clock-alarms out of the atoll session.
#
# alarms.sh [DIR|PKG.deb]  the migration in DIR (session/ next to tests/ by
#                          default), or as the .deb installs it (unpacked
#                          with ar and tar, no dpkg needed)
set -eu

here=$(cd "$(dirname "$0")" && pwd)
FAILS=0
ok() { echo "  ok: $*"; }
fail() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }

src=${1:-$here/../session}

for tool in python3 glib-compile-schemas; do
	command -v $tool >/dev/null || { echo "alarms.sh: needs $tool" >&2; exit 2; }
done
python3 -c 'import gi' 2>/dev/null || { echo "alarms.sh: needs python3 gi (python3-gi)" >&2; exit 2; }

t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT

case $src in
*.deb)
	src=$(cd "$(dirname "$src")" && pwd)/$(basename "$src")
	root=$t/root
	mkdir "$root"
	(cd "$root" && m=$(ar t "$src" | grep '^data\.tar') && case $m in
		*.xz) ar p "$src" "$m" | tar -xJ ;;
		*.zst) ar p "$src" "$m" | zstd -dc | tar -x ;;
		*) ar p "$src" "$m" | tar -x ;;
		esac)
	migrate=$root/usr/libexec/atoll-migrate-alarms
	unit=$root/usr/lib/systemd/user/atoll-migrate-alarms.service
	dropin=$root/usr/lib/systemd/user/vibeos-clock-alarms.service.d/50-atoll.conf
	conf=$root/usr/lib/systemd/user/gnome-session@atoll.target.d/atoll.session.conf
	# Depends may wrap over lines; the commas are the separators
	deps=$(dpkg-deb -f "$src" Depends | tr -d ' \n')
	for want in python3 python3-gi gir1.2-glib-2.0; do
		case ",$deps," in
		*",$want,"*) ok "$want is a Depends" ;;
		*) fail "$want is missing from Depends" ;;
		esac
	done
	;;
*)
	migrate=$src/atoll-migrate-alarms
	unit=$src/atoll-migrate-alarms.service
	dropin=$src/50-atoll.conf
	conf=$src/atoll.session.conf
	;;
esac

echo "alarm migration ($src)"

[ -x "$migrate" ] && ok "atoll-migrate-alarms is there, executable" || fail "no executable atoll-migrate-alarms"
[ -f "$unit" ] && grep -q '^ExecStart=/usr/libexec/atoll-migrate-alarms$' "$unit" &&
	ok "the unit runs the migration" || fail "no unit running the migration"
[ -f "$dropin" ] && grep -q 'gnome-session@atoll.target' "$dropin" &&
	ok "the drop-in skips vibeos-clock-alarms in the atoll session" || fail "no skip on vibeos-clock-alarms"
# the condition itself, run against a stub systemctl: the unit starts after
# graphical-session.target, when the atoll target may still be activating
cond=$(sed -n "s/^ExecCondition=\/bin\/sh -c '\(.*\)'$/\1/p" "$dropin" 2>/dev/null)
mkdir -p "$t/cond-bin"
skips() { printf '#!/bin/sh\necho %s\n' "$1" > "$t/cond-bin/systemctl"; chmod +x "$t/cond-bin/systemctl"
	! PATH="$t/cond-bin:$PATH" sh -c "$cond"; }
[ -n "$cond" ] && skips active && skips activating && ! skips inactive &&
	ok "the condition skips while the atoll target is active or activating, not when inactive" ||
	fail "the condition does not tell the atoll session apart"
[ -f "$conf" ] && grep -q '^Wants=atoll-migrate-alarms.service$' "$conf" &&
	ok "the atoll session wants the migration" || fail "the atoll session does not want the migration"
[ $FAILS = 0 ] || { echo "$FAILS failed"; exit 1; }

# a fixture schema, alone in its own directory so the test cannot pass against
# a host's installed GNOME Clocks (GSETTINGS_SCHEMA_DIR shadows it)
mkdir -p "$t/schemas"
cp "$here/fixtures/org.gnome.clocks.gschema.xml" "$t/schemas/"
glib-compile-schemas --strict "$t/schemas" ||
	{ echo "alarms.sh: the fixture schema does not compile" >&2; exit 2; }

# the stub: the marker proves the stop ran first, the exit code is what the
# real systemctl would give (5: no such unit, 1: a failed stop)
mkdir -p "$t/bin"
	printf '%s\n' '#!/bin/sh' 'echo call >>"$STUB_CALLS"' 'exit "${STUB_RC:?}"' >"$t/bin/systemctl"
chmod +x "$t/bin/systemctl"

with_stub() {
	# stub_*: a shell function shares the caller's variables, and rc is the
	# caller's idea of the exit code under test
	stub_suffix=$1 stub_rc=$2
	shift 2
	env XDG_DATA_HOME="$t/data$stub_suffix" XDG_STATE_HOME="$t/state$stub_suffix" \
		XDG_CONFIG_HOME="$t/config$stub_suffix" GSETTINGS_BACKEND=keyfile \
		GSETTINGS_SCHEMA_DIR="$t/schemas" STUB_CALLS="$t/calls$stub_suffix" \
		STUB_RC="$stub_rc" PATH="$t/bin:$PATH" "$@"
}

# the alarms, one line each, in a fixed order: the ids are random and the
# ring times depend on the clock, so those are only counted, not compared
cat >"$t/dump.py" <<'EOF'
import gi

gi.require_version("GLib", "2.0")
gi.require_version("Gio", "2.0")
from gi.repository import GLib, Gio

lines = []
for a in Gio.Settings.new("org.gnome.clocks").get_value("alarms").unpack():
    days = ",".join(str(d) for d in sorted(a.get("days", []))) or "-"
    ring = "yes" if a.get("ring_time") else "no"
    lines.append("%s %02d:%02d days=%s ring=%s"
                 % (a.get("name", ""), a.get("hour", 0), a.get("minute", 0), days, ring))
lines.sort()
print("\n".join(lines))
EOF

cat >"$t/ring.py" <<'EOF'
import sys
import gi

gi.require_version("GLib", "2.0")
gi.require_version("Gio", "2.0")
from gi.repository import GLib, Gio

now = GLib.DateTime.new_now_local()
seen = 0
for a in Gio.Settings.new("org.gnome.clocks").get_value("alarms").unpack():
    rt = a.get("ring_time")
    if not rt:
        continue
    seen += 1
    # no default timezone: the string must carry its own offset, the form
    # GNOME Clocks' from_iso8601 needs, or the alarm would land disabled
    dt = GLib.DateTime.new_from_iso8601(rt, None)
    if dt is None or dt.compare(now) <= 0:
        print("ring_time %r is not in the future" % rt, file=sys.stderr)
        sys.exit(1)
if seen != 3:
    print("expected 3 ringing alarms, found %d" % seen, file=sys.stderr)
    sys.exit(1)
EOF

# the sample INI: a weekday repeater, a one-shot, a disabled repeater, a
# disabled one-shot with special characters in the label, a Sunday one (the
# non-ASCII name too), the repeater again (a duplicate), and an [instance N]
# group, which is a ringing alarm's state, not an alarm
mkdir -p "$t/data/vibeos.Clock"
cat >"$t/data/vibeos.Clock/alarms.ini" <<'EOF'
[alarm 1]
hour=7
minute=30
days=31
enabled=true
label=Weekdays

[alarm 2]
hour=9
minute=0
days=0
enabled=true
label=One-shot

[alarm 3]
hour=10
minute=15
days=127
enabled=false
label=Snoozy

[alarm 4]
hour=23
minute=45
days=0
enabled=false
label=Early <5> "shift" & 'late'

[alarm 5]
hour=6
minute=0
days=64
enabled=true
label=Sonntag ätzend ☕

[alarm 6]
hour=7
minute=30
days=31
enabled=true
label=Weekdays

[instance 7]
alarm=2
year=2026
month=12
day=12
hour=9
minute=0
state=1
EOF

want=$(cat <<'EOF'
Early <5> "shift" & 'late' 23:45 days=- ring=no
One-shot 09:00 days=- ring=yes
Snoozy 10:15 days=1,2,3,4,5,6,7 ring=no
Sonntag ätzend ☕ 06:00 days=7 ring=yes
Weekdays 07:30 days=1,2,3,4,5 ring=yes
EOF
)

# the migration
rc=0; with_stub "" 5 "$migrate" >/dev/null || rc=$?
[ $rc = 0 ] && ok "the migration exits 0" || fail "the migration exits $rc"
[ -f "$t/state/atoll/alarms-migrated" ] && ok "the run is stamped" || fail "no stamp after the migration"
[ "$(cat "$t/calls" 2>/dev/null || true)" = call ] &&
	ok "a leftover vibeos-clock-alarms is stopped first" || fail "no stop of vibeos-clock-alarms"
[ "$(with_stub "" 5 python3 "$t/dump.py")" = "$want" ] &&
	ok "every alarm is in GNOME Clocks, the duplicate once" || fail "GNOME Clocks has: $(with_stub "" 5 python3 "$t/dump.py")"
with_stub "" 5 python3 "$t/ring.py" && ok "the enabled ones ring in the future, with their offset" || fail "the ring times are off"

# the second run
first=$(with_stub "" 5 python3 "$t/dump.py")
rc=0; with_stub "" 5 "$migrate" >/dev/null || rc=$?
[ $rc = 0 ] && ok "the second run exits 0" || fail "the second run exits $rc"
[ "$(with_stub "" 5 python3 "$t/dump.py")" = "$first" ] &&
	ok "the second run adds nothing" || fail "the second run changed the alarms"
[ "$(cat "$t/calls" 2>/dev/null || true)" = "$(printf 'call\ncall')" ] &&
	ok "the stop runs every session" || fail "no stop on the second run"

# a stampless re-run against the already-migrated key
rm -rf "$t/state"
rc=0; with_stub "" 5 "$migrate" >/dev/null || rc=$?
[ $rc = 0 ] && ok "a stampless re-run exits 0" || fail "a stampless re-run exits $rc"
[ "$(with_stub "" 5 python3 "$t/dump.py")" = "$first" ] &&
	ok "an already-migrated alarm is not added twice" || fail "the re-run duplicated alarms"
[ -f "$t/state/atoll/alarms-migrated" ] && ok "the re-run stamps again" || fail "no stamp after the re-run"

# no INI yet: nothing to take over, and no stamp, so alarms that appear
# later are still picked up
rc=0; with_stub m 5 "$migrate" >/dev/null || rc=$?
[ $rc = 0 ] && ok "without alarms.ini the run is a no-op" || fail "without alarms.ini it exits $rc"
[ ! -e "$t/statem/atoll/alarms-migrated" ] && ok "without alarms.ini nothing is stamped" || fail "a stamp without alarms.ini"
[ -z "$(with_stub m 5 python3 "$t/dump.py")" ] && ok "without alarms.ini GNOME Clocks stays empty" || fail "alarms without a source"

# a failed stop is worth a retry next session: exit 1, no stamp
rc=0; with_stub f 1 "$migrate" >/dev/null 2>&1 || rc=$?
[ $rc != 0 ] && ok "a failed stop fails the run" || fail "a failed stop is ignored"
[ ! -e "$t/statef/atoll/alarms-migrated" ] && ok "a failed stop leaves no stamp" || fail "a stamp after a failed stop"

[ $FAILS = 0 ] || { echo "$FAILS failed"; exit 1; }
echo "all passed"
