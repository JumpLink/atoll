#!/bin/sh
# set-own-password.sh HELPER: vibeos-set-own-password for real, against an /etc of the test's own (PAM's service
# vibeos-set-own-password with pam_unix, a user "user" whose password is the PIN 1478, the group vibeos-swipe), in a user
# and mount namespace of its own (unshare: the test's uid is root there, and that /etc is bind-mounted over the real one
# only there). Nothing on the machine changes. Skipped (77) where unshare cannot make the namespace.
#
#   - a wrong current PIN: 1, nothing changed
#   - from Swipe: the user leaves vibeos-swipe, then the new PIN is the password
#   - from Swipe, gpasswd failing: 4, still Swipe, the password unchanged
#   - a PIN to a PIN (not in vibeos-swipe) and no vibeos-swipe group at all: changed, as before
#   - the new password's form (the argument, pin or pattern) kept as root keeps it, /var/lib/vibeos/screen-lock/user
#     (a /var/lib of the test's own there), 0644; removed when a new password comes without one; untouched by a wrong
#     current one; anything else as the argument a wrong call
set -eu
helper=$(readlink -f "$1")
if ! unshare -r -m true 2> /dev/null || ! command -v openssl > /dev/null || ! command -v gpasswd > /dev/null ||
	! PATH=/usr/sbin:/sbin:$PATH command -v groupadd > /dev/null; then
	echo "SKIP: needs unshare -r -m, gpasswd, groupadd and openssl"
	exit 77
fi
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
mkdir -p "$t/etc/pam.d" "$t/varlib"
cp /etc/ld.so.cache "$t/etc/"
[ ! -e /etc/login.defs ] || cp /etc/login.defs "$t/etc/"
printf 'passwd: files\ngroup: files\nshadow: files\ngshadow: files\n' > "$t/etc/nsswitch.conf"
hash=$(openssl passwd -6 -salt vibeosts 1478)
printf 'root:x:0:0:root:/root:/bin/sh\nuser:x:1000:1000:User:/nonexistent:/bin/sh\n' > "$t/etc/passwd"
printf 'root:*:20000:0:99999:7:::\nuser:%s:20000:0:99999:7:::\n' "$hash" > "$t/etc/shadow"
printf 'root:x:0:\nsudo:x:27:user\nuser:x:1000:\n' > "$t/etc/group"
printf 'root:*::\nsudo:*::user\nuser:!::\n' > "$t/etc/gshadow"
chmod 600 "$t/etc/shadow" "$t/etc/gshadow"
# the package's service, with pam_unix for common-auth and common-account
printf 'auth required pam_unix.so\naccount required pam_unix.so\npassword required pam_unix.so yescrypt\n' \
	> "$t/etc/pam.d/vibeos-set-own-password"
printf 'auth required pam_deny.so\naccount required pam_deny.so\npassword required pam_deny.so\n' > "$t/etc/pam.d/other"

cat > "$t/inside.sh" <<'IN'
set -eu
t=$1 helper=$2
PATH=/usr/sbin:/usr/bin:/sbin:/bin
mount --bind "$t/etc" /etc
mount --bind "$t/varlib" /var/lib
failures=0
run() { # expected status, name, input, the helper's argument (none when left out)
	want=$1 name=$2 input=$3
	got=0
	printf "$input" | env -i PATH=$PATH PKEXEC_UID=1000 "$helper" ${4:+"$4"} 2> "$t/err" || got=$?
	if [ "$got" = "$want" ]; then echo "PASS $name ($got)"; else echo "FAIL $name: $got, not $want: $(cat "$t/err")"; failures=$((failures + 1)); fi
}
expect() { # name, then the command that must succeed
	name=$1
	shift
	if "$@"; then echo "PASS $name"; else echo "FAIL $name"; failures=$((failures + 1)); fi
}
swipe() { getent group vibeos-swipe | cut -d: -f4 | tr , '\n' | grep -qx user; }
not_swipe() { ! swipe; }
hash() { getent shadow user | cut -d: -f2; }
FORM=/var/lib/vibeos/screen-lock/user
form_is() { [ "$(cat "$FORM" 2> /dev/null)" = "$1" ] && [ "$(stat -c '%a %u' "$FORM")" = "644 0" ]; }
no_form() { [ ! -e "$FORM" ]; }
same_password() { [ "$(hash)" = "$before" ]; }
new_password() { [ "$(hash)" != "$before" ]; }

groupadd -r vibeos-swipe
gpasswd -a user vibeos-swipe > /dev/null
before=$(hash)
run 1 "a wrong current PIN: wrong" '0000\0002580\0'
expect "a wrong current PIN: still Swipe" swipe
expect "a wrong current PIN: the password unchanged" same_password

# gpasswd failing, for the helper only: still Swipe, nothing changed
mount --bind /bin/false /usr/bin/gpasswd
run 4 "gpasswd failing: still Swipe" '1478\0002580\0'
umount /usr/bin/gpasswd
expect "gpasswd failing: in vibeos-swipe" swipe
expect "gpasswd failing: the password unchanged" same_password

run 0 "from Swipe to the PIN 2580: changed" '1478\0002580\0' pin
expect "from Swipe: out of vibeos-swipe" not_swipe
expect "from Swipe: a new password" new_password
expect "from Swipe: its form kept, a PIN" form_is pin

run 3 "a form that is neither: a wrong call" '2580\0003690\0' swipe
expect "a form that is neither: the form unchanged" form_is pin

before=$(hash)
run 1 "the old PIN no longer works" '1478\0003690\0' pattern
expect "a wrong current one: the form unchanged" form_is pin
run 0 "a PIN to a pattern: changed" '2580\000123695\0' pattern
expect "a PIN to a pattern: a new password" new_password
expect "a PIN to a pattern: not Swipe" not_swipe
expect "a PIN to a pattern: its form kept, a pattern" form_is pattern
before=$(hash)
run 0 "a pattern to a PIN: changed" '123695\0003690\0' pin
expect "a pattern to a PIN: its form kept, a PIN" form_is pin

groupdel vibeos-swipe
before=$(hash)
run 0 "no vibeos-swipe group: changed, as before" '3690\0001478\0'
expect "no vibeos-swipe group: a new password" new_password
expect "a new password without a form (an older caller): the form removed" no_form
[ "$failures" = 0 ] && echo "ALL PASSED" || { echo "$failures FAILED"; exit 1; }
IN
unshare -r -m sh "$t/inside.sh" "$t" "$helper"
