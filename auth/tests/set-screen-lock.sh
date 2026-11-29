#!/bin/sh
# set-screen-lock.sh HELPER MIGRATE: vibeos-set-screen-lock and vibeos-swipe-migrate for real, against an /etc of the
# test's own: PAM's service "vibeos" with pam_unix, a user "user" (uid 1000, in sudo) whose password is the PIN 1478,
# the group vibeos-swipe, and the real gpasswd writing /etc/group and /etc/gshadow. It runs in a user and mount
# namespace of its own (unshare: the test's uid is root there, and that /etc is bind-mounted over the real one only
# there), so it changes nothing on the machine and needs no privileges. Skipped (77) where unshare cannot do that.
#
#   - outside the namespace (not root) and without PKEXEC_UID, PKEXEC_UID 0 or a wrong argument: a wrong call, 3
#   - no vibeos-swipe group: 2, nothing changed
#   - a wrong PIN: 1, still not in the group; gpasswd failing: 2, not in it; the right PIN: 0, in it; again: 0;
#     "secure": out of it; again: 0
#   - input that is not one secret ending in a NUL: 3
#   - the migration: a user whose dconf says Swipe joins the group, one whose dconf says pin does not
set -eu
helper=$(readlink -f "$1")
migrate=$(readlink -f "$2")
if ! unshare -r -m true 2> /dev/null || ! command -v gpasswd > /dev/null || ! command -v openssl > /dev/null ||
	! command -v dconf > /dev/null || ! PATH=/usr/sbin:/sbin:$PATH command -v groupadd > /dev/null; then
	echo "SKIP: needs unshare -r -m, gpasswd, groupadd, openssl and dconf"
	exit 77
fi
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT

# outside: not root
status=0
printf '1478\0' | PKEXEC_UID=1000 "$helper" swipe 2> /dev/null || status=$?
[ "$status" = 3 ] || { echo "FAIL not root: $status"; exit 1; }
echo "PASS not root: a wrong call"

mkdir -p "$t/etc/pam.d" "$t/home/user/.config/dconf" "$t/home/other/.config/dconf" "$t/kf/swipe" "$t/kf/pin" "$t/bin"
cp /etc/ld.so.cache "$t/etc/"
[ ! -e /etc/login.defs ] || cp /etc/login.defs "$t/etc/"
printf 'passwd: files\ngroup: files\nshadow: files\ngshadow: files\n' > "$t/etc/nsswitch.conf"
hash=$(openssl passwd -6 -salt vibeosts 1478)
cat > "$t/etc/passwd" <<EOF
root:x:0:0:root:/root:/bin/sh
user:x:1000:1000:User:$t/home/user:/bin/sh
other:x:1001:1001:Other:$t/home/other:/bin/sh
EOF
cat > "$t/etc/shadow" <<EOF
root:*:20000:0:99999:7:::
user:$hash:20000:0:99999:7:::
other:$hash:20000:0:99999:7:::
EOF
cat > "$t/etc/group" <<EOF
root:x:0:
sudo:x:27:user,other
user:x:1000:
other:x:1001:
EOF
cat > "$t/etc/gshadow" <<EOF
root:*::
sudo:*::user,other
user:!::
other:!::
EOF
chmod 600 "$t/etc/shadow" "$t/etc/gshadow"
printf 'auth required pam_unix.so\naccount required pam_unix.so\n' > "$t/etc/pam.d/vibeos"
printf 'auth required pam_deny.so\naccount required pam_deny.so\n' > "$t/etc/pam.d/other"
# the dconf databases the migration reads: user's says Swipe, other's says PIN
printf "[vibeos/Shell]\nlock-type='swipe'\n" > "$t/kf/swipe/00"
printf "[vibeos/Shell]\nlock-type='pin'\n" > "$t/kf/pin/00"
dconf compile "$t/home/user/.config/dconf/user" "$t/kf/swipe"
dconf compile "$t/home/other/.config/dconf/user" "$t/kf/pin"
# runuser, as the namespace can be no other user: the command as it is
printf '#!/bin/sh\nshift 3\nexec "$@"\n' > "$t/bin/runuser"
chmod 755 "$t/bin/runuser"

cat > "$t/inside.sh" <<'EOF'
set -eu
t=$1 helper=$2 migrate=$3
PATH=/usr/sbin:/usr/bin:/sbin:/bin
mount --bind "$t/etc" /etc
failures=0
run() { # expected-status name input args...
	want=$1 name=$2 input=$3
	shift 3
	got=0
	printf "$input" | env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin ${PKEXEC_UID:+PKEXEC_UID=$PKEXEC_UID} "$helper" "$@" \
		2> "$t/err" || got=$?
	if [ "$got" = "$want" ]; then echo "PASS $name ($got)"; else echo "FAIL $name: $got, not $want: $(cat "$t/err")"; failures=$((failures + 1)); fi
}
member() { getent group vibeos-swipe | cut -d: -f4 | tr , '\n' | grep -qx "$1"; }
expect() { # name condition...
	name=$1
	shift
	if "$@"; then echo "PASS $name"; else echo "FAIL $name"; failures=$((failures + 1)); fi
}

unset PKEXEC_UID
run 3 "no PKEXEC_UID: a wrong call" '1478\0' swipe
PKEXEC_UID=0 run 3 "PKEXEC_UID 0 (root): a wrong call" '1478\0' swipe
PKEXEC_UID=1000 run 3 "an unknown command: a wrong call" '' lock
PKEXEC_UID=1000 run 3 "no command: a wrong call" ''
PKEXEC_UID=4321 run 3 "no such user: a wrong call" '1478\0' swipe
PKEXEC_UID=1000 run 2 "no vibeos-swipe group: not done" '1478\0' swipe
PKEXEC_UID=1000 run 2 "secure without the group: not done" '' secure

groupadd -r vibeos-swipe
PKEXEC_UID=1000 run 1 "a wrong PIN: wrong" '1479\0' swipe
expect "a wrong PIN: still not in vibeos-swipe" sh -c '! getent group vibeos-swipe | cut -d: -f4 | grep -q user'
PKEXEC_UID=1000 run 3 "no NUL at the end: a wrong call" '1478' swipe
PKEXEC_UID=1000 run 3 "more after the NUL: a wrong call" '1478\0x' swipe
PKEXEC_UID=1000 run 3 "an empty secret: a wrong call" '\0' swipe
mount --bind /bin/false /usr/bin/gpasswd
PKEXEC_UID=1000 run 2 "gpasswd failing: not done" '1478\0' swipe
umount /usr/bin/gpasswd
expect "gpasswd failing: not in vibeos-swipe" sh -c '! getent group vibeos-swipe | cut -d: -f4 | grep -q user'
PKEXEC_UID=1000 run 0 "the right PIN: Swipe" '1478\0' swipe
expect "the right PIN: in vibeos-swipe" member user
expect "gshadow lists it too" grep -q '^vibeos-swipe:.*:user$' /etc/gshadow
PKEXEC_UID=1000 run 0 "Swipe again: done, nothing to change" '1478\0' swipe
PKEXEC_UID=1000 run 0 "secure: done" '' secure
expect "secure: out of vibeos-swipe" sh -c '! getent group vibeos-swipe | cut -d: -f4 | grep -q user'
PKEXEC_UID=1000 run 0 "secure again: done, nothing to change" '' secure

# the migration
PATH="$t/bin:/usr/sbin:/usr/bin:/sbin:/bin" sh "$migrate" > "$t/migrate.out"
expect "migration: the user whose lock was Swipe keeps it" member user
expect "migration: the user with a PIN gets nothing" sh -c '! getent group vibeos-swipe | cut -d: -f4 | tr , "\n" | grep -qx other'
expect "migration: it says so" grep -q 'user keeps the Swipe screen lock' "$t/migrate.out"
[ "$failures" = 0 ] && echo "ALL PASSED" || { echo "$failures FAILED"; exit 1; }
EOF
unshare -r -m sh "$t/inside.sh" "$t" "$helper" "$migrate"
