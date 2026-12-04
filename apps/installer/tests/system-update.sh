#!/bin/sh
# system-update.sh HELPER UNHOLD: vibeos-system-update's plan against apt's own resolver, in a made-up world: a phone
# of 0.1.6 (a dpkg status of its own: VibeOS's libraries pinned exactly by its apps and Navi, its WebKit held at
# +neo1, a Debian package held, an old icon pack), a "Debian" archive, and a VibeOS archive whose main component has
# 0.1.6 and the keyring 1:0.1.7 (its sources add the system component, its pin and vibeos-unhold-builds = UNHOLD) and
# whose system component has 0.1.7. apt-get -s only: nothing is installed. No root, no network.
#   - the phone's own sources see only the keyring; the plan under the NEW keyring's configuration (preplan) sees
#     the whole update: the set at its exact versions, WebKit unheld (the keyring's own rule), the Debian hold kept,
#     the icon pack removed because its successor replaces it (named second in its Replaces and Conflicts: every name
#     of a field counts), Debian moving only where a dependency needs it;
#   - refused: Navi without a 0.1.7 build (it would be removed), a removal nobody replaces, a held Debian package
#     a dependency needs;
#   - the steps after the keyring: system without the device package and the keyring, device alone;
#   - an install cut short: the named plan refuses; a half-installed package's removal is refused; the repair
#     (--fix-broken alone, the half-installed package unpacked first) removes nothing; the plan after it moves the rest;
#     a repair only a removal makes is refused;
#   - index (App Installer's guard): nothing under 0.1.6's sources, the system component's packages once it is named;
#   - the battery rule;
#   - the progress: an install step follows dpkg alone, never the "downloaded" lines of debs it already has.
set -eu
HELPER=$(realpath "$1"); UNHOLD=$(realpath "$2")
for p in apt-get apt-ftparchive dpkg-deb dpkg-query; do
	command -v "$p" > /dev/null || { echo "SKIP: no $p"; exit 77; }
done
t=$(mktemp -d "${TMPDIR:-/tmp}/system-update-test.XXXXXX") || exit 1
[ -n "${KEEP:-}" ] || trap 'rm -rf "${t:?}"' EXIT
fail=0
ok() { echo "ok: $*"; }
no() { echo "FAIL: $*"; fail=1; }

# deb NAME VERSION REPO-DIR [control lines...]: an empty arch-all package
deb() {
	n=$1 v=$2 dir=$3; shift 3
	d=$t/build/$n-$v; mkdir -p "$d/DEBIAN" "$dir"
	{ printf 'Package: %s\nVersion: %s\nArchitecture: all\nMaintainer: t <t@example.org>\nDescription: %s\n' "$n" "$v" "$n"
	  for l in "$@"; do printf '%s\n' "$l"; done; } > "$d/DEBIAN/control"
	dpkg-deb --root-owner-group -b -Zgzip "$d" "$dir/${n}_$(echo "$v" | tr : _)_all.deb" > /dev/null
}
# repo DIR SUITE COMPONENT ORIGIN: dists/SUITE/COMPONENT/binary-arm64/Packages and a Release saying ORIGIN
index() {
	r=$1 suite=$2 comp=$3 origin=$4
	mkdir -p "$r/dists/$suite/$comp/binary-arm64"
	(cd "$r" && apt-ftparchive packages "pool/$comp" > "dists/$suite/$comp/binary-arm64/Packages" 2> /dev/null)
}
release() {
	r=$1 suite=$2 origin=$3 comps=$4
	(cd "$r/dists/$suite" && apt-ftparchive -o APT::FTPArchive::Release::Origin="$origin" \
		-o APT::FTPArchive::Release::Label="$origin" -o APT::FTPArchive::Release::Suite="$suite" \
		-o APT::FTPArchive::Release::Codename="$suite" -o APT::FTPArchive::Release::Components="$comps" \
		-o APT::FTPArchive::Release::Architectures=arm64 release . > Release.tmp && mv Release.tmp Release)
}

D=$t/debian V=$t/vibeos
# Debian: a library the 0.1.7 app needs newer, a package with a newer version nobody needs, a held package
deb libdeb 1.0 "$D/pool/main"; deb libdeb 1.1 "$D/pool/main"
deb other 1.0 "$D/pool/main"; deb other 2.0 "$D/pool/main"
deb heldlib 1.0 "$D/pool/main"; deb heldlib 2.0 "$D/pool/main"
deb webkit 2.0 "$D/pool/main"; deb webkit 2.1 "$D/pool/main"
index "$D" sid main Debian; release "$D" sid Debian main

# the keyring 1:0.1.7: the sources with the system component (Signed-By its key, as the real one's: Trusted here), the
# key, the pin, the unhold script
k=$t/build/keyring-root
mkdir -p "$k/etc/apt/sources.list.d" "$k/etc/apt/preferences.d" "$k/usr/libexec/vibeos-archive-keyring" "$k/usr/share/keyrings"
printf 'Types: deb\nURIs: file:%s\nSuites: forky\nComponents: main system\nTrusted: yes\nSigned-By: /usr/share/keyrings/vibeos-archive-keyring.gpg\n' "$V" \
	> "$k/etc/apt/sources.list.d/vibeos.sources"
: > "$k/usr/share/keyrings/vibeos-archive-keyring.gpg"
printf 'Package: webkit\nPin: version /\\+neo[0-9]+$/\nPin-Priority: 990\n' > "$k/etc/apt/preferences.d/vibeos-builds.pref"
cp "$UNHOLD" "$k/usr/libexec/vibeos-archive-keyring/vibeos-unhold-builds"
mkdir -p "$k/DEBIAN"
printf 'Package: vibeos-archive-keyring\nVersion: 1:0.1.7\nArchitecture: all\nMaintainer: t <t@example.org>\nDescription: k\n' \
	> "$k/DEBIAN/control"
mkdir -p "$V/pool/main"; dpkg-deb --root-owner-group -b -Zgzip "$k" "$V/pool/main/vibeos-archive-keyring_0.1.7_all.deb" > /dev/null

# VibeOS main: 0.1.6 (the libraries pinned exactly), the keyring
deb vibeos-archive-keyring 1:0.1.6 "$V/pool/main"
deb libv 1:0.1.6 "$V/pool/main"
deb vibeos-app 1:0.1.6 "$V/pool/main" "Depends: libv (= 1:0.1.6)"
deb vibeos-navi 1:0.1.6 "$V/pool/main" "Depends: libv (= 1:0.1.6)"
deb vibeos 1:0.1.6 "$V/pool/main" "Depends: vibeos-app"
deb vibeos-device-x 0.1.6 "$V/pool/main"
deb webkit 2.0+neo1 "$V/pool/main"
# VibeOS system: 0.1.7
mksystem() {	# NAVI (yes/no) EXTRA-APP-CONTROL HELDLIB-DEP
	rm -rf "${V:?}/pool/system"
	deb libv 1:0.1.7 "$V/pool/system"
	deb vibeos-app 1:0.1.7 "$V/pool/system" "Depends: libv (= 1:0.1.7), libdeb (>= 1.1)${3:+, $3}" ${2:+"$2"}
	[ "$1" = no ] || deb vibeos-navi 1:0.1.7 "$V/pool/system" "Depends: libv (= 1:0.1.7)"
	deb vibeos 1:0.1.7 "$V/pool/system" "Depends: vibeos-app, vibeos-iconpack-new"
	# the replaced package is not its fields' first name (the plan of 0.1.7+1 and before read only the first)
	deb vibeos-iconpack-new 1:0.1.7 "$V/pool/system" "Replaces: neo-iconpack-gone, neo-iconpack-old (<< 1:0.1.7)" \
		"Conflicts: neo-iconpack-gone, neo-iconpack-old"
	deb vibeos-device-x 1:0.1.7 "$V/pool/system"
	deb webkit 2.0+neo6 "$V/pool/system"
	index "$V" forky main VibeOS; index "$V" forky system VibeOS; release "$V" forky VibeOS "main system"
}
mksystem yes "" ""

# the phone: dpkg's status, the sources of 0.1.6 (main only)
mkdir -p "$t/dpkg/updates" "$t/dpkg/info" "$t/etc/sources.list.d" "$t/etc/preferences.d" "$t/lists/partial" \
	"$t/cache/archives/partial" "$t/etc/apt.conf.d"
st() {	# NAME VERSION [STATUS] [DEPENDS]
	printf 'Package: %s\nStatus: %s ok installed\nPriority: optional\nArchitecture: all\nVersion: %s\n' "$1" "${3:-install}" "$2"
	[ -z "${4:-}" ] || printf 'Depends: %s\n' "$4"
	printf 'Maintainer: t <t@example.org>\nDescription: %s\n\n' "$1"
}
{ st vibeos-archive-keyring 1:0.1.6; st libv 1:0.1.6
  st vibeos-app 1:0.1.6 install "libv (= 1:0.1.6)"; st vibeos-navi 1:0.1.6 install "libv (= 1:0.1.6)"
  st vibeos 1:0.1.6 install vibeos-app; st vibeos-device-x 0.1.6; st webkit 2.0+neo1 hold
  st heldlib 1.0 hold; st libdeb 1.0; st other 1.0; st neo-iconpack-old 0.1.4; } > "$t/dpkg/status"
printf 'Types: deb\nURIs: file:%s\nSuites: sid\nComponents: main\nTrusted: yes\n' "$D" > "$t/etc/sources.list.d/debian.sources"
printf 'Types: deb\nURIs: file:%s\nSuites: forky\nComponents: main\nTrusted: yes\n' "$V" > "$t/etc/sources.list.d/vibeos.sources"
cat > "$t/apt.conf" <<CONF
Dir "$t/"; Dir::State "$t/"; Dir::State::lists "$t/lists/"; Dir::State::status "$t/dpkg/status";
Dir::Cache "$t/cache/"; Dir::Cache::archives "$t/cache/archives/"; Dir::Etc "$t/etc/";
Dir::Etc::sourcelist "/dev/null"; Dir::Etc::sourceparts "$t/etc/sources.list.d/";
Dir::Etc::preferencesparts "$t/etc/preferences.d/"; Dir::Etc::parts "$t/etc/apt.conf.d/"; Dir::Log "$t/";
APT::Architecture "arm64"; APT::Architectures { "arm64"; }; Acquire::Languages "none";
Debug::NoLocking "true"; APT::Sandbox::User "$(id -un)";
CONF
export APT_CONFIG="$t/apt.conf" VIBEOS_SU_ADMINDIR="$t/dpkg" TMPDIR="$t"
apt-get -q update > "$t/update.log" 2>&1 || { cat "$t/update.log"; exit 1; }

has() { grep -qx "$1" "$2"; }
lacks() { ! grep -q "$1" "$2"; }

# 1. the phone's own sources: only the keyring is new, and no system component for the guard
[ -z "$(sh "$HELPER" index)" ] && ok "0.1.6's sources: index empty" || no "index under 0.1.6's sources: $(sh "$HELPER" index)"
sh "$HELPER" plan "$t/p1"
if has 'set vibeos-archive-keyring 1:0.1.6 1:0.1.7' "$t/p1" && [ "$(grep -c '^set ' "$t/p1")" = 1 ]; then
	ok "0.1.6's sources: the keyring alone"; else no "0.1.6's sources"; cat "$t/p1"; fi

# 2. under the new keyring's configuration: the whole update, before anything changed
sh "$HELPER" preplan "$t/p2" 1:0.1.7 > "$t/p2.log" 2>&1 || { no "preplan failed"; cat "$t/p2.log"; }
for l in 'set vibeos-archive-keyring 1:0.1.6 1:0.1.7' 'set libv 1:0.1.6 1:0.1.7' 'set vibeos-app 1:0.1.6 1:0.1.7' \
	'set vibeos-navi 1:0.1.6 1:0.1.7' 'set vibeos 1:0.1.6 1:0.1.7' 'set vibeos-device-x 0.1.6 1:0.1.7' \
	'set webkit 2.0+neo1 2.0+neo6' 'inst libdeb 1.0 1.1' 'inst vibeos-iconpack-new - 1:0.1.7' \
	'remv neo-iconpack-old 0.1.4 vibeos-iconpack-new' 'rc 0'; do
	has "$l" "$t/p2" || no "preplan lacks: $l"
done
lacks '^inst other ' "$t/p2" || no "preplan moves Debian's 'other', which nothing needs"
lacks '^inst heldlib ' "$t/p2" || no "preplan moves the held Debian package"
lacks '^refuse' "$t/p2" || no "preplan refused: $(grep '^refuse' "$t/p2")"
[ "$fail" = 0 ] && ok "the new keyring's plan: the set at exact versions, WebKit unheld, the icon pack replaced, Debian as needed"
[ "$fail" = 0 ] || cat "$t/p2"
# nothing changed: the phone's status and sources are as they were
grep -q '^Status: hold ok installed' "$t/dpkg/status" && grep -q 'Components: main$' "$t/etc/sources.list.d/vibeos.sources" &&
	ok "preplan changed nothing" || no "preplan changed the phone's files"

# 2b. no build hold to lift (the S5e 12-04: Debian's WebKit, unheld): the unhold list is empty, and the plan is still the
#     whole update. An empty list once emptied the plan's copy of the status: an empty plan, "nothing to update"
sed -i '/^Package: webkit$/,/^$/ s/^Status: hold/Status: install/' "$t/dpkg/status"
sh "$HELPER" preplan "$t/p2b" 1:0.1.7 > "$t/p2b.log" 2>&1 || { no "preplan with no build hold failed"; cat "$t/p2b.log"; }
has 'set vibeos-archive-keyring 1:0.1.6 1:0.1.7' "$t/p2b" && has 'set vibeos 1:0.1.6 1:0.1.7' "$t/p2b" &&
	has 'set webkit 2.0+neo1 2.0+neo6' "$t/p2b" && has 'rc 0' "$t/p2b" && lacks '^refuse' "$t/p2b" &&
	ok "no build hold to lift: the whole update all the same" || { no "no build hold to lift"; cat "$t/p2b"; }
sed -i '/^Package: webkit$/,/^$/ s/^Status: install/Status: hold/' "$t/dpkg/status"

# 2c. another entry for the archive on the phone (an opt-in such as vibeos-mutter.sources: the S20 12-04): the same URI
#     and suite, Signed-By the keyring's key. The plan under the new keyring reads it with the unpacked key too (apt
#     refuses one source with two Signed-By values, which preplan reported as the network), and Debian's as it is
M=$t/etc/sources.list.d/vibeos-mutter.sources
printf 'Types: deb\nURIs: file:%s\nSuites: forky\nComponents: main\nTrusted: yes\nSigned-By: /usr/share/keyrings/vibeos-archive-keyring.gpg\n' \
	"$V" > "$M"
sh "$HELPER" preplan "$t/p2c" 1:0.1.7 > "$t/p2c.log" 2>&1 || { no "preplan with another entry for the archive failed"; cat "$t/p2c.log"; }
has 'set vibeos-archive-keyring 1:0.1.6 1:0.1.7' "$t/p2c" && has 'set vibeos 1:0.1.6 1:0.1.7' "$t/p2c" &&
	has 'inst libdeb 1.0 1.1' "$t/p2c" && has 'rc 0' "$t/p2c" && lacks '^refuse' "$t/p2c" &&
	grep -qx 'Signed-By: /usr/share/keyrings/vibeos-archive-keyring.gpg' "$M" &&
	ok "another entry for the archive: the whole update, Debian read, the phone's entry unchanged" ||
	{ no "another entry for the archive"; cat "$t/p2c"; }
rm -f "${M:?}"

# 3. no 0.1.7 Navi: refused, nothing removed
mksystem no "" ""
sh "$HELPER" preplan "$t/p3" 1:0.1.7 > /dev/null 2>&1 || true
has 'refuse removal vibeos-navi' "$t/p3" && ok "no Navi 0.1.7: refused, Navi named" || { no "Navi's removal"; cat "$t/p3"; }

# 4. a removal nobody replaces (Conflicts without Replaces): refused
mksystem yes "Conflicts: other" ""
sh "$HELPER" preplan "$t/p4" 1:0.1.7 > /dev/null 2>&1 || true
has 'refuse removal other' "$t/p4" && ok "a removal without a replacement: refused" || { no "unreplaced removal"; cat "$t/p4"; }

# 5. a dependency on a held Debian package's newer version: refused, the hold kept
mksystem yes "" "heldlib (>= 2.0)"
sh "$HELPER" preplan "$t/p5" 1:0.1.7 > /dev/null 2>&1 || true
grep -Eq '^refuse (held|resolve|missing)' "$t/p5" && lacks '^inst heldlib ' "$t/p5" &&
	ok "a held Debian package in the way: refused ($(grep '^refuse' "$t/p5" | head -1 | cut -c1-60))" ||
	{ no "held Debian package"; cat "$t/p5"; }

# 6. the steps once the keyring is in (its sources, WebKit unheld): system without keyring and device; device alone
mksystem yes "" ""
cp "$k/etc/apt/sources.list.d/vibeos.sources" "$t/etc/sources.list.d/vibeos.sources"
cp "$k/etc/apt/preferences.d/vibeos-builds.pref" "$t/etc/preferences.d/"
sed -i -e '/^Package: vibeos-archive-keyring$/,/^$/ s/^Version: .*/Version: 1:0.1.7/' \
	-e '/^Package: webkit$/,/^$/ s/^Status: hold/Status: install/' "$t/dpkg/status"
apt-get -q update > "$t/update.log" 2>&1 || { cat "$t/update.log"; exit 1; }
sh "$HELPER" plan "$t/p6" system
grep -q '^inst vibeos-app ' "$t/p6" && lacks '^inst vibeos-device-x ' "$t/p6" && lacks '^inst vibeos-archive-keyring ' "$t/p6" &&
	has 'rc 0' "$t/p6" && lacks '^refuse' "$t/p6" && ok "step system: without the device package" ||
	{ no "step system"; cat "$t/p6"; }
sh "$HELPER" plan "$t/p7" device
has 'inst vibeos-device-x 0.1.6 1:0.1.7' "$t/p7" && [ "$(grep -c '^inst ' "$t/p7")" = 1 ] && lacks '^refuse' "$t/p7" &&
	ok "step device: the device package alone" || { no "step device"; cat "$t/p7"; }
sh "$HELPER" index > "$t/index"
has 'libv 1:0.1.7' "$t/index" && has 'webkit 2.0+neo6' "$t/index" && has 'vibeos-device-x 1:0.1.7' "$t/index" &&
	lacks 'webkit 2.1' "$t/index" && lacks '1:0.1.6' "$t/index" && [ "$(wc -l < "$t/index")" = 7 ] &&
	ok "index: the system component's 7 packages, nothing of main or Debian" || { no "index"; cat "$t/index"; }
# the pin alone would not choose for the plan: Debian's newer webkit 2.1 is never taken
lacks '^inst webkit [^ ]* 2.1$' "$t/p6" && ok "Debian's newer WebKit not taken" || no "Debian's WebKit taken"

# 8. an install cut short (T3's kill): vibeos-app unpacked at 1:0.1.7 before its exact libv and Debian's libdeb 1.1,
# vibeos-navi half installed (dpkg keeps the old version until an unpack ends). With packages named, apt's solver gives
# up on that state: the plan refuses, nothing runs. --fix-broken alone would remove the half-installed Navi: refused,
# which is why the repair first unpacks Navi's candidate from apt's cache (dpkg, not testable here: below, the state it
# leaves). Then --fix-broken alone installs what vibeos-app and Navi need and configures them, removing nothing, and
# the plan moves the rest. A repair apt can only make by removing (a version no archive has) is refused.
cp "$t/dpkg/status" "$t/status-6"
sed -i -e '/^Package: vibeos-app$/,/^$/ { s/^Status: .*/Status: install ok unpacked/; s/^Version: .*/Version: 1:0.1.7/; s/^Depends: .*/Depends: libv (= 1:0.1.7), libdeb (>= 1.1)/ }' \
	-e '/^Package: vibeos-navi$/,/^$/ s/^Status: .*/Status: install ok half-installed/' "$t/dpkg/status"
sh "$HELPER" plan "$t/p8" > /dev/null 2>&1 || true
grep -q '^refuse' "$t/p8" && ok "cut inside the install: the named plan refuses (nothing would run)" ||
	{ no "the named plan on a cut install did not refuse"; cat "$t/p8"; }
sh "$HELPER" fixplan "$t/f8" > /dev/null 2>&1 || true
has 'refuse removal vibeos-navi' "$t/f8" && ok "--fix-broken alone with Navi half installed: its removal refused" ||
	{ no "a half-installed package's removal"; cat "$t/f8"; }
# what unpack_half leaves: Navi's candidate unpacked
sed -i -e '/^Package: vibeos-navi$/,/^$/ { s/^Status: .*/Status: install ok unpacked/; s/^Version: .*/Version: 1:0.1.7/; s/(= 1:0.1.6)/(= 1:0.1.7)/ }' "$t/dpkg/status"
sh "$HELPER" fixplan "$t/f9" > /dev/null 2>&1 || true
has 'inst libv 1:0.1.6 1:0.1.7' "$t/f9" && has 'inst libdeb 1.0 1.1' "$t/f9" && has 'rc 0' "$t/f9" &&
	lacks '^refuse' "$t/f9" && lacks '^remv' "$t/f9" && grep -q '^Conf vibeos-app ' "$t/f9.sim" && grep -q '^Conf vibeos-navi ' "$t/f9.sim" &&
	ok "the repair: libv and libdeb in, vibeos-app and Navi configured, nothing removed" || { no "the repair"; cat "$t/f9" "$t/f9.sim"; }
# the repair done
sed -i -e '/^Package: \(libv\|vibeos-navi\|vibeos-app\)$/,/^$/ { s/^Status: .*/Status: install ok installed/; s/^Version: 1:0.1.6$/Version: 1:0.1.7/ }' \
	-e '/^Package: libdeb$/,/^$/ s/^Version: .*/Version: 1.1/' "$t/dpkg/status"
sh "$HELPER" plan "$t/p9" > /dev/null 2>&1 || true
has 'set vibeos 1:0.1.6 1:0.1.7' "$t/p9" && has 'set vibeos-device-x 0.1.6 1:0.1.7' "$t/p9" && lacks '^set libv ' "$t/p9" &&
	lacks '^set vibeos-app ' "$t/p9" && has 'rc 0' "$t/p9" && lacks '^refuse' "$t/p9" &&
	ok "after the repair: the plan moves the rest" || { no "the plan after the repair"; cat "$t/p9"; }
cp "$t/status-6" "$t/dpkg/status"
sed -i -e '/^Package: vibeos-app$/,/^$/ { s/^Status: .*/Status: install ok unpacked/; s/^Version: .*/Version: 1:0.1.8/; s/^Depends: .*/Depends: libv (= 1:0.1.7), nowhere-lib/ }' "$t/dpkg/status"
sh "$HELPER" fixplan "$t/f10" > /dev/null 2>&1 || true
grep -q '^refuse removal' "$t/f10" && ok "a repair only a removal makes: refused ($(grep '^refuse' "$t/f10" | head -1 | cut -c1-50))" ||
	{ no "the repair's refusal"; cat "$t/f10" "$t/f10.sim"; }
cp "$t/status-6" "$t/dpkg/status"

# 7. the battery: 20 % on battery refused, 20 % on a charger, 50 %, no battery at all
pw=$t/power
mkdir -p "$pw/battery" "$pw/usb"
echo Battery > "$pw/battery/type"; echo 20 > "$pw/battery/capacity"; echo Discharging > "$pw/battery/status"
echo USB > "$pw/usb/type"; echo 0 > "$pw/usb/online"
VIBEOS_SU_POWER=$pw sh "$HELPER" check-power && no "20 % on battery allowed" || ok "20 % on battery: refused"
echo 1 > "$pw/usb/online"
VIBEOS_SU_POWER=$pw sh "$HELPER" check-power && ok "20 % on a charger: allowed" || no "20 % on a charger refused"
echo 0 > "$pw/usb/online"; echo 50 > "$pw/battery/capacity"
VIBEOS_SU_POWER=$pw sh "$HELPER" check-power && ok "50 %: allowed" || no "50 % refused"
VIBEOS_SU_POWER=$t/nothing sh "$HELPER" check-power && ok "no battery: allowed" || no "no battery refused"

# the progress: apt_run itself (cut out of the helper) over a made-up apt-get that reports its debs downloaded at
# 100 %, as apt does for debs it has, and then dpkg's progress. Every percent it writes, in order.
printf '%s\n' 'printf "dlstatus:1:0.0:Retrieving file 1\ndlstatus:1:100.0:Downloaded\npmstatus:a:0.0:Preparing\npmstatus:a:50.0:Unpacking a\npmstatus:a:100.0:Installed a\n" >&3' > "$t/fake-apt"
{
	echo 'RUN=$1; S_PERCENT=0 S_DETAIL=; status_write() { printf "%s " "$S_PERCENT"; }'
	sed -n '/^apt_run() {/,/^}/p' "$HELPER"
	echo 'APTGET="sh $2"; apt_run 45 90 system install a; echo; S_PERCENT=0; apt_run 10 45 download install a; echo'
} > "$t/apt-run.sh"
grep -q '^apt_run() {' "$t/apt-run.sh" || no "apt_run not found in the helper"
prog=$(sh "$t/apt-run.sh" "$t" "$t/fake-apt" 2>&1 | tr '\n' '/')
[ "$prog" = "45 67 90 /10 45 /" ] && ok "progress: install 45 67 90, download 10 45" || no "progress: $prog"

[ "$fail" = 0 ] && echo "ALL PASSED" || echo "FAILED"
exit "$fail"
