#!/bin/sh
# keyring-rekey.sh REKEY: vibeos-keyring-rekey against a gnome-keyring of the test's own (its session bus, HOME and
# runtime directory in a temporary directory), as Settings runs it for the screen lock: the login keyring has the PIN
# 1478 and a secret.
#
#   - PIN to Swipe (--new-empty, the current PIN): the keyring opens with no password, not with the PIN; the secret kept
#   - Swipe to a new PIN (--current-empty): it opens with the new PIN; the secret kept
#   - a rekey that fails leaves the keyring with the password it had, which the owner knows, never another one:
#       a wrong current PIN with the keyring locked (exit 2): it still opens with the PIN, its file unchanged;
#       no gnome-keyring to ask (exit 1): its file unchanged;
#       --new-empty with a password given (a wrong call): refused, its file unchanged
#   - a wrong current PIN with the keyring unlocked: the copy, with a backup of the old file; it opens with the new
#     (known) password, the secret kept
# Not run by meson: it starts gnome-keyring-daemon (skipped without it, dbus-run-session or python3-gi). It runs in a user
# and mount namespace of its own whose /etc/passwd gives the test's uid the test's home: the rekey keeps its backup in
# the home passwd names, never in $HOME, and the machine's own keyrings are never touched.
set -eu
rekey=$(readlink -f "$1")
here=$(cd "$(dirname "$0")" && pwd)
for p in gnome-keyring-daemon dbus-run-session python3 unshare; do
	command -v "$p" > /dev/null || { echo "SKIP: no $p"; exit 77; }
done
unshare -r -m true 2> /dev/null || { echo "SKIP: unshare -r -m cannot make a namespace here"; exit 77; }
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
mkdir -p "$t/home" "$t/data" "$t/config" "$t/cache"
mkdir -m 700 "$t/run"
cat > "$t/inside.sh" <<'IN'
set -eu
here=$1 rekey=$2 t=$3
failures=0
check() { # name, then the command that must succeed
	name=$1
	shift
	if "$@"; then echo "PASS $name"; else echo "FAIL $name"; failures=$((failures + 1)); fi
}
status() { # expected status, name, input, args...
	want=$1 name=$2 input=$3
	shift 3
	got=0
	printf "$input" | python3 "$rekey" "$@" > "$t/out" 2>&1 || got=$?
	if [ "$got" = "$want" ]; then echo "PASS $name ($got)"; else echo "FAIL $name: $got, not $want: $(cat "$t/out")"; failures=$((failures + 1)); fi
}
kc() { python3 "$here/keyring-check.py" "$@"; }
file=$HOME/.local/share/keyrings/login.keyring
same() { cmp -s "$file" "$t/before"; }
opens() { kc opens-with "$1"; }
not_opens() { ! kc opens-with "$1"; }
secret_kept() { kc opens-with "$1" && [ "$(kc value mail)" = "hunter2" ]; }

# the session's login keyring: the PIN 1478, unlocked as the lock screen's PAM leaves it, with a secret in it
printf 1478 | gnome-keyring-daemon --unlock --components=secrets > /dev/null
kc add mail hunter2
check "start: it opens with the PIN" opens 1478

status 0 "PIN to Swipe" '\n1478\n' --new-empty
check "Swipe: it opens with no password" opens ''
check "Swipe: kept without a password (gnome-keyring's plain file)" sh -c 'head -c 9 "$0" | grep -q "^\[keyring\]"' "$file"
check "Swipe: the secret kept" secret_kept ''

status 0 "Swipe to a new PIN (a wrong second line: the empty one is tried first)" '2580\n9999\n' --current-empty
check "new PIN: no longer with no password" not_opens ''
check "new PIN: encrypted again" sh -c 'head -c 12 "$0" | grep -q "^GnomeKeyring"' "$file"
check "new PIN: it opens with it" opens 2580
check "new PIN: the secret kept" secret_kept 2580

kc lock
cp "$file" "$t/before"
status 2 "failed: a wrong current PIN, the keyring locked" '\n0000\n' --new-empty
check "failed, locked: the file is unchanged" same
check "failed, locked: not with no password" not_opens ''
check "failed, locked: it still opens with the PIN the owner knows" opens 2580
check "failed, locked: the secret kept" secret_kept 2580

kc lock
cp "$file" "$t/before"
got=0
printf '\n2580\n' | DBUS_SESSION_BUS_ADDRESS=unix:path=$t/nobus python3 "$rekey" --new-empty > "$t/out" 2>&1 || got=$?
check "failed, no gnome-keyring: an error (exit $got)" [ "$got" = 1 ]
check "failed, no gnome-keyring: the file is unchanged" same
check "failed, no gnome-keyring: it still opens with the PIN" opens 2580

cp "$file" "$t/before"
status 1 "a wrong call: --new-empty with a password" '1111\n2580\n' --new-empty
status 1 "a wrong call: an unknown option" '1111\n2580\n' --everything
check "wrong calls: the file is unchanged" same
check "wrong calls: it still opens with the PIN" opens 2580

# unlocked, with a current PIN that is not the keyring's: copied into a new keyring, the old file kept
status 0 "a drifted keyring, unlocked: copied" '\n0000\n' --new-empty
check "copied: it opens with the new password, none" opens ''
check "copied: the secret kept" secret_kept ''
check "copied: the old file kept" sh -c 'ls "$HOME"/.local/share/keyrings/login.keyring.before-rekey-* > /dev/null'

[ "$failures" = 0 ] && echo "ALL PASSED" || { echo "$failures FAILED"; exit 1; }
IN
# the namespace's passwd: its root (the test's uid) lives in the test's home
printf 'root:x:0:0:root:%s:/bin/sh\n' "$t/home" > "$t/passwd"
unshare -r -m sh -c 'mount --bind "$1/passwd" /etc/passwd && exec env -i PATH=/usr/bin:/bin HOME="$1/home" \
	XDG_RUNTIME_DIR="$1/run" XDG_DATA_HOME="$1/home/.local/share" XDG_CONFIG_HOME="$1/config" \
	XDG_CACHE_HOME="$1/cache" LANG=C.UTF-8 dbus-run-session -- sh "$1/inside.sh" "$2" "$3" "$1"' sh "$t" "$here" "$rekey"
