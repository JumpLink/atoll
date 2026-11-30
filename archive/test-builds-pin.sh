#!/bin/sh
# test-builds-pin.sh: the WebKitGTK pin (vibeos-builds.pref) and vibeos-unhold-builds, against apt's own resolver
# (apt-get -s in a made-up root: nothing installed) and dpkg-query over a made-up status. Two repositories: "Debian"
# with WebKitGTK 2.54.2-2 and a newer 2.54.3-1, and the VibeOS archive with 2.54.2-2+neo6. A phone of 0.1.6 holds
# +neo1, a hand-installed one +neo4: held, the upgrade keeps them (the problem); with the hold lifted and the pin the
# archive's +neo6 comes, without the pin Debian's newer version would; a newer Debian version installed is not
# downgraded, +neo6 installed stays. vibeos-unhold-builds lifts a hold only on a +neo version and only on the
# packages the file names, waits for dpkg's lock, and does nothing without the file. apt-mark is a stand-in here (the
# real one writes the machine's own dpkg selections); dpkg-query is the real one, on the made-up status. Needs
# apt-get, apt-ftparchive and dpkg-query; no root, no network.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
PREF=$here/vibeos-builds.pref
UNHOLD=$here/vibeos-unhold-builds
t=$(mktemp -d "${TMPDIR:-/tmp}/builds-pin.XXXXXX")
trap 'rm -rf "$t"' EXIT
fail=0
ok() { echo "ok: $*"; }
bad() { echo "FAIL: $*"; fail=$((fail + 1)); }

LIBS="libwebkitgtk-6.0-4 libjavascriptcoregtk-6.0-1"
# repo NAME VERSION...: a flat repository with both libraries at each version (no files: apt-get -s needs none)
repo() {
	r=$t/repo-$1; shift; mkdir -p "$r"
	for v; do for p in $LIBS; do
		printf 'Package: %s\nVersion: %s\nArchitecture: arm64\nMaintainer: t <t@example.org>\nFilename: ./%s_%s_arm64.deb\nSize: 1\nSHA256: %s\nDescription: t\n\n' \
			"$p" "$v" "$p" "$v" 0000000000000000000000000000000000000000000000000000000000000000 >> "$r/Packages"
	done; done
	(cd "$r" && apt-ftparchive release . > Release)
}
repo debian 2.54.2-2 2.54.3-1
repo vibeos 2.54.2-2+neo6
mkdir -p "$t/lists/partial"
printf 'deb [trusted=yes] file:%s ./\ndeb [trusted=yes] file:%s ./\n' "$t/repo-debian" "$t/repo-vibeos" > "$t/sources.list"

# root NAME STATE VERSION [pin]: a made-up root whose status has both libraries at VERSION, STATE "hold" or "install"
root() {
	d=$t/root-$1; mkdir -p "$d/prefs" "$d/empty" "$d/cache/archives/partial" "$d/admin/updates" "$d/admin/info"
	: > "$d/admin/status"
	for p in $LIBS; do
		printf 'Package: %s\nStatus: %s ok installed\nPriority: optional\nSection: libs\nArchitecture: arm64\nMaintainer: t <t@example.org>\nVersion: %s\nDescription: t\n\n' \
			"$p" "$2" "$3" >> "$d/admin/status"
	done
	[ "${4:-}" != pin ] || cp "$PREF" "$d/prefs/vibeos-builds.pref"
	cat > "$d/apt.conf" <<-A
	Dir "$d/"; Dir::State "$d/"; Dir::State::lists "$t/lists/"; Dir::State::status "$d/admin/status";
	Dir::State::extended_states "$d/extended_states"; Dir::Cache "$d/cache/"; Dir::Etc "$d/";
	Dir::Etc::sourcelist "$t/sources.list"; Dir::Etc::sourceparts "$d/empty"; Dir::Etc::preferences "$d/empty/none";
	Dir::Etc::preferencesparts "$d/prefs"; Dir::Etc::parts "$d/empty"; Dir::Log "$d/";
	APT::Architecture "arm64"; APT::Architectures { "arm64"; }; Acquire::Languages "none"; Debug::NoLocking "true";
	A
}
# upgrade NAME: what apt-get -s full-upgrade installs, "PACKAGE VERSION" per line, sorted
upgrade() {
	APT_CONFIG=$t/root-$1/apt.conf apt-get -s -q full-upgrade 2> "$t/root-$1/err" > "$t/root-$1/out" || { bad "$1: apt-get exit $?"; cat "$t/root-$1/err"; }
	sed -n 's/^Inst \([^ ]*\) \[[^]]*\] (\([^ ]*\) .*/\1 \2/p' "$t/root-$1/out" | sort | tr '\n' ';'
}
want() { [ "$2" = "$3" ] && ok "$1: $3" || bad "$1: got '$2', want '$3'"; }
NEO6="libjavascriptcoregtk-6.0-1 2.54.2-2+neo6;libwebkitgtk-6.0-4 2.54.2-2+neo6;"

root lists install 2.54.2-2+neo4 pin
APT_CONFIG=$t/root-lists/apt.conf apt-get -q update > "$t/update.log" 2>&1 || { cat "$t/update.log"; exit 1; }

# the pin itself: apt reads the file without a complaint, and gives +neo6 990, Debian's versions 500
APT_CONFIG=$t/root-lists/apt.conf apt-cache policy libwebkitgtk-6.0-4 > "$t/policy" 2> "$t/policy.err"
[ ! -s "$t/policy.err" ] && ok "apt reads vibeos-builds.pref without a warning" || { bad "apt warns about the pin:"; cat "$t/policy.err"; }
grep -A1 -F ' 2.54.2-2+neo6 990' "$t/policy" > /dev/null && ok "+neo6 at 990" || { bad "+neo6 is not at 990:"; cat "$t/policy"; }
grep -A1 -F ' 2.54.3-1 500' "$t/policy" > /dev/null && ok "Debian's 2.54.3-1 at 500" || { bad "Debian's 2.54.3-1 is not at 500"; cat "$t/policy"; }

root held-neo1 hold 2.54.2-2+neo1 pin
want "0.1.6 image, +neo1 held, with the pin" "$(upgrade held-neo1)" ""
root held-neo4 hold 2.54.2-2+neo4 pin
want "hand install, +neo4 held, with the pin" "$(upgrade held-neo4)" ""
root free-neo4 install 2.54.2-2+neo4 pin
want "+neo4 not held, with the pin" "$(upgrade free-neo4)" "$NEO6"
root free-neo1-nopin install 2.54.2-2+neo1
want "+neo1 not held, without the pin (why the pin)" "$(upgrade free-neo1-nopin)" \
	"libjavascriptcoregtk-6.0-1 2.54.3-1;libwebkitgtk-6.0-4 2.54.3-1;"
root debian-newer install 2.54.3-1 pin
want "Debian's newer 2.54.3-1 installed, with the pin: no downgrade" "$(upgrade debian-newer)" ""
root debian-same install 2.54.2-2 pin
want "Debian's 2.54.2-2 installed, with the pin" "$(upgrade debian-same)" "$NEO6"
root neo6 install 2.54.2-2+neo6 pin
want "+neo6 installed, with the pin" "$(upgrade neo6)" ""

# vibeos-unhold-builds, with the real dpkg-query on a made-up status and an apt-mark that records what it is asked and
# turns "hold" into "install" in that status (after LOCKED failures: dpkg's lock)
mkdir -p "$t/bin"
cat > "$t/bin/dpkg-query" <<-'S'
#!/bin/sh
exec /usr/bin/dpkg-query --admindir="$ADMIN" "$@"
S
cat > "$t/bin/apt-mark" <<-'S'
#!/bin/sh
n=$(cat "$ADMIN/locked" 2>/dev/null || echo 0)
[ "$n" -le 0 ] || { echo $((n - 1)) > "$ADMIN/locked"; echo "E: Could not get lock" >&2; exit 100; }
echo "$*" >> "$ADMIN/apt-mark.log"
[ "$1" = unhold ] || exit 1; shift
for p; do
	awk -v p="$p" '/^Package: /{c = ($2 == p)} c && /^Status: hold /{sub(/^Status: hold /, "Status: install ")} {print}' \
		"$ADMIN/status" > "$ADMIN/status.new" && mv "$ADMIN/status.new" "$ADMIN/status"
done
S
chmod 755 "$t/bin/dpkg-query" "$t/bin/apt-mark"
# unhold NAME [env...]: runs vibeos-unhold-builds on root NAME's status; its output in root-NAME/unhold.out
unhold() {
	n=$1; shift
	env PATH="$t/bin:$PATH" ADMIN="$t/root-$n/admin" VIBEOS_BUILDS_PREF="$t/root-$n/prefs/vibeos-builds.pref" \
		VIBEOS_UNHOLD_WAIT=0 "$@" sh "$UNHOLD" > "$t/root-$n/unhold.out" 2>&1 && echo 0 > "$t/root-$n/unhold.rc" ||
		echo $? > "$t/root-$n/unhold.rc"
}
marks() { cat "$t/root-$1/admin/apt-mark.log" 2>/dev/null | tr '\n' ';'; }

unhold held-neo4
want "unhold +neo4: exit" "$(cat "$t/root-held-neo4/unhold.rc")" 0
want "unhold +neo4: apt-mark" "$(marks held-neo4)" "unhold libwebkitgtk-6.0-4 libjavascriptcoregtk-6.0-1;"
want "held +neo4, unheld by it, with the pin: the upgrade" "$(upgrade held-neo4)" "$NEO6"
echo 2 > "$t/root-held-neo1/admin/locked"
unhold held-neo1
want "unhold +neo1 after 2 locked tries: exit" "$(cat "$t/root-held-neo1/unhold.rc")" 0
want "held +neo1, unheld after the lock, with the pin: the upgrade" "$(upgrade held-neo1)" "$NEO6"
grep -q 'no longer held' "$t/root-held-neo1/unhold.out" && ok "it says what it unheld" || bad "no message: $(cat "$t/root-held-neo1/unhold.out")"
root locked hold 2.54.2-2+neo4 pin; echo 9 > "$t/root-locked/admin/locked"
unhold locked VIBEOS_UNHOLD_TRIES=3
want "dpkg locked throughout: exit" "$(cat "$t/root-locked/unhold.rc")" 1
want "dpkg locked throughout: still held" "$(upgrade locked)" ""
root held-debian hold 2.54.2-2 pin
unhold held-debian
want "a hold on Debian's 2.54.2-2: exit" "$(cat "$t/root-held-debian/unhold.rc")" 0
want "a hold on Debian's 2.54.2-2: apt-mark not called" "$(marks held-debian)" ""
[ ! -s "$t/root-held-debian/unhold.out" ] && ok "nothing to do: silent" || bad "said: $(cat "$t/root-held-debian/unhold.out")"
root nopin hold 2.54.2-2+neo4
unhold nopin
want "no pin file: exit" "$(cat "$t/root-nopin/unhold.rc")" 0
want "no pin file: apt-mark not called" "$(marks nopin)" ""
# a package the file does not name keeps its hold, +neo or not
root other hold 2.54.2-2+neo4 pin
sed -i 's/^Package: libjavascriptcoregtk-6.0-1$/Package: libjavascriptcoregtk-4.1-0/' "$t/root-other/admin/status"
unhold other
want "a package the file does not name: apt-mark" "$(marks other)" "unhold libwebkitgtk-6.0-4;"

echo "test-builds-pin: $fail failed"
[ $fail = 0 ]
