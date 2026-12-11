#!/bin/sh
# password.sh [--refusals | --deb PKG.deb] [HELPER DIR]: atoll-password's two helpers (password/), copied from VibeOS
# Settings so that a system without vibeos-settings still moves the account password and the login keyring together.
#
#   HELPER, DIR   the built atoll-set-own-password and the directory with the sources (atoll-keyring-rekey, the policy,
#                 the rules, the PAM service); without them the package's own build/ and password/ next to tests/
#   --refusals    only what needs no privileges: the helper refuses a call that pkexec did not make or a malformed
#                 input (exit 3), and the polkit policy and rules point at the path the package installs (debian/rules
#                 runs this)
#   --deb PKG.deb the same checks on the files as the .deb installs them (unpacked with ar and tar), HELPER and DIR
#                 taken from the package
#
# Without --refusals also (with --deb on the unpacked files): the helper for real against PAM and pam_unix (exit 0 and the new hash, 1 for a wrong current
# secret with nothing changed, the form file "pin N" or "password" decided from the new secret, and the first boot: an
# empty current secret only while the form file is root's "first", once, and refused where that mark is a symbolic
# link, writable by anyone, or says anything besides), then
# atoll-keyring-rekey against a gnome-keyring-daemon on a D-Bus session of its own. The first needs a user and a mount
# namespace of its own (unshare -r -m: /etc is then the test's, nothing on the machine changes) or, in a throw-away
# container, ATOLL_TEST_THROWAWAY=1 (it then writes the real /etc: a user "pintest" and the PAM service). Skipped (77)
# where neither exists.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
mode=full
deb=
case ${1:-} in
--refusals) mode=refusals; shift ;;
--deb) mode=deb; deb=$2; shift 2 ;;
esac
FAILS=0
ok() { echo "  ok: $*"; }
fail() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }

t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT

if [ "$mode" = deb ]; then
	mkdir "$t/root"
	m=$(ar t "$deb" | grep '^data\.tar')
	case $m in
	*.xz) ar p "$deb" "$m" | tar -xJ -C "$t/root" ;;
	*.zst) ar p "$deb" "$m" | zstd -dc | tar -x -C "$t/root" ;;
	*.gz) ar p "$deb" "$m" | tar -xz -C "$t/root" ;;
	*) ar p "$deb" "$m" | tar -x -C "$t/root" ;;
	esac
	helper=$t/root/usr/libexec/atoll-set-own-password
	rekey=$t/root/usr/libexec/atoll-keyring-rekey
	policy=$t/root/usr/share/polkit-1/actions/org.atoll.set-own-password.policy
	rules=$t/root/usr/share/polkit-1/rules.d/50-atoll-set-own-password.rules
	pam=$t/root/usr/lib/pam.d/atoll-set-own-password
else
	helper=${1:-$here/../build/atoll-set-own-password}
	dir=${2:-$here/../password}
	rekey=$dir/atoll-keyring-rekey
	policy=$dir/org.atoll.set-own-password.policy
	rules=$dir/50-atoll-set-own-password.rules
	pam=$dir/atoll-set-own-password.pam
fi
helper=$(readlink -f "$helper")
rekey=$(readlink -f "$rekey")

echo "the files:"
for f in "$helper" "$rekey"; do
	[ -x "$f" ] && ok "$(basename "$f") is executable" || fail "$f is missing or not executable"
done
for f in "$policy" "$rules" "$pam"; do
	[ -s "$f" ] && ok "$(basename "$f") is there" || fail "$f is missing"
done
want=/usr/libexec/atoll-set-own-password
grep -q "<annotate key=\"org.freedesktop.policykit.exec.path\">$want</annotate>" "$policy" &&
	ok "the policy's exec.path is $want" || fail "the policy's exec.path is not $want"
grep -q '<action id="org.atoll.set-own-password">' "$policy" && ok "the policy's action is org.atoll.set-own-password" ||
	fail "the policy's action id"
grep -q '<allow_active>yes</allow_active>' "$policy" && grep -q '<allow_any>no</allow_any>' "$policy" &&
	grep -q '<allow_inactive>no</allow_inactive>' "$policy" && ok "the policy grants the active session only" ||
	fail "the policy's defaults"
grep -q '"org.atoll.set-own-password"' "$rules" && grep -q 'subject.local && subject.active ? polkit.Result.YES : polkit.Result.NO' "$rules" &&
	ok "the rules name the same action and grant the active local session only" || fail "the rules"
if [ "$mode" != deb ]; then
	grep -q '^build/atoll-set-own-password usr/libexec$' "$here/../debian/atoll-password.install" &&
		ok "debian/atoll-password.install puts the helper at $want" || fail "debian/atoll-password.install"
	# the image: the package loop carries atoll-password, and check-image.sh really checks it (rules runs this, so
	# the package build fails on a tree that drops either)
	grep -q 'for p in .*atoll-password' "$here/../image/fetch.sh" &&
		ok "fetch.sh's package loop carries atoll-password onto the image" || fail "fetch.sh's package loop does not carry atoll-password"
	grep -qF 'set -- "$ATOLL_DEBS/${p}_"*.deb' "$here/../image/fetch.sh" &&
		ok "the loop's glob takes any arch, so the arm64 deb passes the exactly-one check" ||
		fail "the loop's glob takes only _all debs, and atoll-password is arm64"
	grep -qF 'dpkg --verify atoll-password' "$here/../image/check-image.sh" &&
		ok "check-image.sh really checks atoll-password" || fail "check-image.sh does not check atoll-password"
fi
if command -v xmllint > /dev/null; then
	xmllint --noout "$policy" 2> /dev/null && ok "the policy is well-formed XML" || fail "the policy is not well-formed"
fi

echo "the refusals (exit 3, nothing read from a terminal):"
refuse() { # NAME, then env and arguments for the helper; the input in $in
	name=$1
	shift
	got=0
	printf "$in" | env -i PATH=/usr/bin:/bin "$@" > "$t/out" 2>&1 || got=$?
	[ "$got" = 3 ] && ok "$name: 3" || fail "$name: $got, not 3: $(head -n 2 "$t/out")"
}
in='1478\0002580\0'
refuse "not run by pkexec (no PKEXEC_UID)" "$helper"
refuse "an empty PKEXEC_UID" PKEXEC_UID= "$helper"
refuse "root as the caller (PKEXEC_UID=0)" PKEXEC_UID=0 "$helper"
refuse "a user that does not exist" PKEXEC_UID=4000000 "$helper"
refuse "not a number" PKEXEC_UID=root "$helper"
refuse "an argument" PKEXEC_UID=1000 "$helper" pin
if [ "$(id -u)" != 0 ]; then
	refuse "not root, as pkexec makes it" PKEXEC_UID="$(id -u)" "$helper"
fi
echo "(the input checks need root and a user: in the PAM section)"

if [ "$mode" = refusals ]; then
	[ "$FAILS" = 0 ] && echo "ALL PASSED" || { echo "$FAILS FAILED"; exit 1; }
	exit 0
fi

echo "the helper against PAM:"
isolated=
if unshare -r -m true 2> /dev/null && command -v openssl > /dev/null; then
	isolated=1
elif [ "${ATOLL_TEST_THROWAWAY:-}" = 1 ] && [ "$(id -u)" = 0 ] && command -v useradd > /dev/null; then
	isolated=0
fi
if [ -z "$isolated" ]; then
	echo "  SKIP: needs unshare -r -m, or ATOLL_TEST_THROWAWAY=1 as root in a throw-away container"
else
	mkdir -p "$t/etc/pam.d" "$t/varlib"
	cat > "$t/inside.sh" <<'IN'
set -eu
t=$1 helper=$2 isolated=$3 pamfile=$4
PATH=/usr/sbin:/usr/bin:/sbin:/bin
if [ "$isolated" = 1 ]; then
	cp /etc/ld.so.cache "$t/etc/"
	[ ! -e /etc/login.defs ] || cp /etc/login.defs "$t/etc/"
	printf 'passwd: files\ngroup: files\nshadow: files\ngshadow: files\n' > "$t/etc/nsswitch.conf"
	hash=$(openssl passwd -6 -salt atollts 1478)
	printf 'root:x:0:0:root:/root:/bin/sh\npintest:x:1000:1000:User:/nonexistent:/bin/sh\n' > "$t/etc/passwd"
	printf 'root:*:20000:0:99999:7:::\npintest:%s:20000:0:99999:7:::\n' "$hash" > "$t/etc/shadow"
	printf 'root:x:0:\npintest:x:1000:\n' > "$t/etc/group"
	printf 'root:*::\npintest:!::\n' > "$t/etc/gshadow"
	chmod 600 "$t/etc/shadow" "$t/etc/gshadow"
	# pam_unix for common-auth and common-account, which the namespace's /etc has none of
	printf 'auth required pam_unix.so\naccount required pam_unix.so\npassword required pam_unix.so yescrypt\n' \
		> "$t/etc/pam.d/atoll-set-own-password"
	printf 'auth required pam_deny.so\naccount required pam_deny.so\npassword required pam_deny.so\n' > "$t/etc/pam.d/other"
	mount --bind "$t/etc" /etc
	mount --bind "$t/varlib" /var/lib
else
	useradd -m -u 1000 pintest
	echo pintest:1478 | chpasswd
	cp "$pamfile" /etc/pam.d/atoll-set-own-password
fi
FORM=/var/lib/atoll/screen-lock/pintest
failures=0
run() { # expected status, name, input (the argument is whatever follows)
	want=$1 name=$2 input=$3
	shift 3
	got=0
	printf "$input" | env -i PATH=$PATH PKEXEC_UID=1000 "$helper" "$@" 2> "$t/err" || got=$?
	if [ "$got" = "$want" ]; then echo "  ok: $name ($got)"; else echo "  FAIL: $name: $got, not $want: $(cat "$t/err")"; failures=$((failures + 1)); fi
}
expect() { name=$1; shift; if "$@"; then echo "  ok: $name"; else echo "  FAIL: $name"; failures=$((failures + 1)); fi; }
hash() { getent shadow pintest | cut -d: -f2; }
form_is() { [ "$(cat "$FORM" 2> /dev/null)" = "$1" ] && [ "$(stat -c '%a %u' "$FORM")" = "644 0" ]; }
no_form() { [ ! -e "$FORM" ]; }
same() { [ "$(hash)" = "$before" ]; }
changed() { [ "$(hash)" != "$before" ]; }
# the new password really is the password: pam_unix's own check of the hash against the secret, by python's crypt-less route
checks() { # SECRET: does the shadow hash match it (openssl cannot read yescrypt: ask PAM through the helper's service)
	printf 'import sys,ctypes\nl=ctypes.CDLL("libcrypt.so.1")\nl.crypt.restype=ctypes.c_char_p\nl.crypt.argtypes=[ctypes.c_char_p,ctypes.c_char_p]\nh=sys.argv[2].encode()\nsys.exit(0 if l.crypt(sys.argv[1].encode(),h)==h else 1)\n' > "$t/chk.py"
	python3 "$t/chk.py" "$1" "$(hash)"
}

before=$(hash)
run 3 "a new secret of 3 bytes: refused" '1478\000258\0'
run 3 "no second NUL: refused" '1478\0002580'
run 3 "only one secret: refused" '1478\0'
run 3 "an empty current secret: refused" '\0002580\0'
expect "the refusals changed nothing" same
run 1 "a wrong current secret" '0000\0002580\0'
expect "a wrong current secret: the password unchanged" same
expect "a wrong current secret: no form file" no_form

run 0 "a PIN, 2580" '1478\0002580\0'
expect "the PIN is the password" checks 2580
expect "the form is pin 4" form_is "pin 4"
before=$(hash)
run 1 "the old PIN no longer works" '1478\0003690\0'
expect "a wrong current secret: the form untouched" form_is "pin 4"
expect "a wrong current secret: the password unchanged" same
run 0 "a PIN to a password, correct horse" '2580\000correct horse\0'
expect "the password is the password" checks "correct horse"
expect "the form is password" form_is password
run 0 "a password with a digit in it, 1234a" 'correct horse\0001234a\0'
expect "digits and a letter: the form is password" form_is password
run 0 "back to a long PIN, 123456" '1234a\000123456\0'
expect "the form is pin 6 again" form_is "pin 6"
run 0 "13 digits, 1234567890123" '123456\0001234567890123\0'
expect "13 digits: past the PIN pad, the form is password" form_is password
run 0 "12 digits, 123456789012" '1234567890123\000123456789012\0'
expect "12 digits: the form is pin 12" form_is "pin 12"
before=$(hash)
rm -f "$FORM.new"
expect "no half-written form file left" [ ! -e "$FORM.new" ]

# the first boot: the form file says "first" (image/system.sh writes it before the image has ever run), and only then
# an empty current secret sets the first one. The file is the whole of the bypass: it is taken away as the secret is
# set, so it works once
mark() { printf 'first\n' > "$FORM"; chmod "${1:-644}" "$FORM"; }
echo "  the first boot (the mark image/system.sh writes):"
before=$(hash)
mark
run 1 "the mark does not excuse a wrong current secret" '0000\0001357\0'
expect "a wrong current secret: the mark untouched" form_is first
expect "a wrong current secret: the password unchanged" same
mark 666
run 3 "a mark anyone may write: refused" '\0001357\0'
expect "a mark anyone may write: the password unchanged" same
rm -f "$FORM"
ln -s /etc/hostname "$FORM"
run 3 "a mark that is a symbolic link: refused" '\0001357\0'
expect "a symbolic link: the password unchanged" same
rm -f "$FORM"
printf 'first and then some\n' > "$FORM"
run 3 "a mark with one word more: refused" '\0001357\0'
expect "one word more: the password unchanged" same
mark
run 0 "no current secret while the mark is there, 1357" '\0001357\0'
expect "the new PIN is the password" checks 1357
expect "the mark is gone, the form is pin 4" form_is "pin 4"
before=$(hash)
run 3 "no current secret a second time: refused" '\0002468\0'
expect "the second call changed nothing" same
expect "the second call left the form alone" form_is "pin 4"
run 0 "the first PIN unlocks a change of its own" '1357\0002468\0'
expect "the form is pin 4 still" form_is "pin 4"
[ "$failures" = 0 ] && echo "ALL PASSED" || { echo "$failures FAILED"; exit 1; }
IN
	if [ "$isolated" = 1 ]; then
		unshare -r -m sh "$t/inside.sh" "$t" "$helper" 1 "$pam" > "$t/inside.out" 2>&1 || true
	else
		sh "$t/inside.sh" "$t" "$helper" 0 "$pam" > "$t/inside.out" 2>&1 || true
	fi
	cat "$t/inside.out"
	grep -q '^ALL PASSED' "$t/inside.out" || fail "the PAM section did not pass"
fi

echo "atoll-keyring-rekey against gnome-keyring-daemon:"
if command -v dbus-run-session > /dev/null && command -v gnome-keyring-daemon > /dev/null && command -v secret-tool > /dev/null &&
	python3 -c 'import gi' 2> /dev/null; then
	cat > "$t/rekey-inside.sh" <<'IN'
set -eu
t=$1 rekey=$2
export HOME=$t/home XDG_DATA_HOME=$t/home/.local/share XDG_RUNTIME_DIR=$t/run
mkdir -p "$HOME" "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
start() { # PASSWORD: a keyring daemon that unlocks the login keyring with it, as pam_gnome_keyring does at login
	printf %s "$1" | gnome-keyring-daemon --unlock --components=secrets > /dev/null
}
stop() { pkill -u "$(id -u)" gnome-keyring-d || true; sleep 1; }
start oldpin
printf 'a secret of the user' | secret-tool store --label=probe app atoll-test
printf 'newpin\noldpin\n' | python3 "$rekey"
[ "$(secret-tool lookup app atoll-test)" = "a secret of the user" ] && echo "  ok: the secret is still there after the rekey" || { echo "  FAIL: secret lost"; exit 1; }
stop
start newpin
[ "$(secret-tool lookup app atoll-test)" = "a secret of the user" ] && echo "  ok: the login keyring unlocks with the new password" || { echo "  FAIL: not unlocked by the new password"; exit 1; }
stop
start oldpin
if secret-tool lookup app atoll-test 2> /dev/null | grep -q .; then echo "  FAIL: the old password still unlocks it"; exit 1; else echo "  ok: the old password no longer unlocks it"; fi
stop
echo "ALL PASSED"
IN
	got=0
	timeout 120 dbus-run-session -- sh "$t/rekey-inside.sh" "$t" "$rekey" > "$t/rekey.out" 2>&1 || got=$?
	cat "$t/rekey.out"
	[ "$got" = 0 ] && grep -q '^ALL PASSED' "$t/rekey.out" || fail "the rekey section did not pass ($got)"
else
	echo "  SKIP: needs dbus-run-session, gnome-keyring-daemon, secret-tool and python3-gi"
fi

[ "$FAILS" = 0 ] && echo "ALL PASSED" || { echo "$FAILS FAILED"; exit 1; }
