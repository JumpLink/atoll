#!/bin/bash
# Checks the developer's sandbox (vibeos-sandbox dev, src/vs-dev.h) with the real bubblewrap: what a build can see and
# change, what it cannot reach, and that it never runs outside.
#
#   verify-dev.sh VIBEOS-SANDBOX
#
# Needs bubblewrap that works for this user (user namespaces); without it, it skips (77).
set -u

VS=${1:?vibeos-sandbox}
PASS=0
FAIL=0

skip () { echo "SKIP  $*"; exit 77; }
command -v bwrap > /dev/null || skip "no bubblewrap"
bwrap --unshare-user --ro-bind /usr /usr --symlink usr/lib /lib --symlink usr/lib64 /lib64 --symlink usr/bin /bin \
  true 2> /dev/null || skip "bubblewrap does not run here"

T=$(mktemp -d "${TMPDIR:-/tmp}/verify-dev.XXXXXX") || exit 1
: "${T:?}"
trap 'kill "$SLEEPER" 2> /dev/null; rm -rf "$T"' EXIT
mkdir -p "$T/proj" "$T/build" "$T/other" "$T/home"
echo secret > "$T/other/secret.txt"
echo source > "$T/proj/file.txt"
sleep 120 &
SLEEPER=$!

ok () { PASS=$((PASS + 1)); echo "ok    $*"; }
bad () { FAIL=$((FAIL + 1)); echo "FAIL  $*"; }
check () { # description, expected, got
  if [ "$2" = "$3" ]; then ok "$1"; else bad "$1: wanted \"$2\", got \"$3\""; fi
}
dev () { "$VS" dev --ro-bind "$T/proj" --bind "$T/build" --chdir "$T/proj" "$@"; }

check "the project is read" "source" "$(dev -- cat file.txt)"
dev -- sh -c "echo x > $T/proj/new 2> /dev/null"
[ -e "$T/proj/new" ] && bad "the project was written" || ok "the project was not written"
dev -- sh -c "echo built > $T/build/out"
check "the build directory is written" "built" "$(cat "$T/build/out" 2> /dev/null)"
check "a directory not named is not there" "gone" "$(dev -- sh -c "[ -e $T/other/secret.txt ] && echo seen || echo gone")"
check "the user's home is empty" "0" "$(dev -- sh -c 'ls -A "$HOME" | wc -l' | tr -d ' ')"
check "it is not root" "$(id -u)" "$(dev -- id -u)"
check "no network but the loopback" "lo" "$(dev -- sh -c "tail -n +3 /proc/net/dev | cut -d: -f1 | tr -d ' ' | tr '\n' ' ' | sed 's/ *$//'")"
check "no /run" "gone" "$(dev -- sh -c '[ -e /run ] && echo seen || echo gone')"
check "no device identity" "0" "$(dev -- sh -c 'wc -c < /etc/machine-id' | tr -d ' ')"
check "no core files" "0" "$(dev -- sh -c 'ulimit -c')"
check "files are limited" "$((4 * 1024 * 1024 * 2))" "$(dev -- sh -c 'ulimit -f')"
check "or as asked" "2048" "$(dev --max-file-size 1048576 -- sh -c 'ulimit -f')"
check "other processes are not there" "gone" "$(dev -- sh -c "kill -0 $SLEEPER 2> /dev/null && echo seen || echo gone")"
check "it has the processes of its own only" "yes" "$(dev -- sh -c '[ "$(ls /proc | grep -c "^[0-9]")" -lt 10 ] && echo yes || echo no')"
check "the exit status passes" "7" "$(dev -- sh -c 'exit 7'; echo $?)"
check "the working directory" "$T/proj" "$(dev -- pwd)"

# nothing of the caller's environment but what a build needs
check "no secrets in the environment" "none" "$(AWS_SECRET_ACCESS_KEY=x SSH_AUTH_SOCK=/x DBUS_SESSION_BUS_ADDRESS=x \
  "$VS" dev -- sh -c 'env | grep -E "^(AWS_|SSH_|DBUS_)" > /dev/null && echo some || echo none')"
check "but the compiler's settings" "/opt/p" "$(PKG_CONFIG_PATH=/opt/p "$VS" dev -- sh -c 'echo $PKG_CONFIG_PATH')"
check "and a PATH of the system's" "/usr/local/bin:/usr/bin:/bin" "$(PATH=$T/evil:$PATH "$VS" dev -- sh -c 'echo $PATH')"

# the home it is given
echo mine > "$T/home/keep"
check "a home given is its own" "mine" "$("$VS" dev --home "$T/home" -- sh -c 'cat "$HOME/keep"')"
"$VS" dev --home "$T/home" -- sh -c 'echo wrote > "$HOME/new"'
check "and writable" "wrote" "$(cat "$T/home/new" 2> /dev/null)"

# a directory inside a read-only one, bound writable, is writable
mkdir -p "$T/proj/out"
"$VS" dev --ro-bind "$T/proj" --bind "$T/proj/out" -- sh -c "echo y > $T/proj/out/f; echo y > $T/proj/g" 2> /dev/null
check "an inner writable directory" "y" "$(cat "$T/proj/out/f" 2> /dev/null)"
[ -e "$T/proj/g" ] && bad "the outer directory was written" || ok "the outer directory stayed read-only"

# bound by descriptor: what is bound is the directory vibeos-sandbox opened, never a link put in its place, and the
# command holds none of the descriptors
check "no descriptor of the host's directories inside" "0" \
  "$(dev -- sh -c "ls -l /proc/\$\$/fd/ | grep -c '$T'" | tr -d ' ')"
mkdir -p "$T/swap/subprojects" "$T/outside" "$T/outside2" "$T/race/sub"
ln -s "$T/other" "$T/proj/link"
"$VS" dev --bind "$T/proj/link" -- touch "$T/ran-link" 2> /dev/null
check "a link to bind writable is refused" "125 notrun" "$? $([ -e "$T/ran-link" ] && echo ran || echo notrun)"
"$VS" dev --ro-bind "$T/proj/link" -- touch "$T/ran-link" 2> /dev/null
check "and read-only" "125 notrun" "$? $([ -e "$T/ran-link" ] && echo ran || echo notrun)"
# swapped for a link while the command runs (a fetch step, its project's subprojects/): what it writes stays in the
# directory that was bound, or goes nowhere
"$VS" dev --ro-bind "$T/swap" --bind "$T/swap/subprojects" --chdir "$T/swap" -- \
  sh -c 'echo up > subprojects/started; while [ ! -e go ]; do sleep 0.05; done; echo escaped > subprojects/w' \
  2> /dev/null &
STEP=$!
for _ in $(seq 100); do [ -e "$T/swap/subprojects/started" ] && break; sleep 0.05; done
mv "$T/swap/subprojects" "$T/swap/moved" && ln -s "$T/outside" "$T/swap/subprojects" && touch "$T/swap/go"
wait "$STEP"
check "swapped for a link while it runs: nothing written outside" "0" "$(ls -A "$T/outside" | wc -l | tr -d ' ')"
# and while it starts: a directory and a link to outside exchanged as fast as they can be, against many starts
ln -s "$T/outside2" "$T/race/link"
python3 -I - "$T/race/sub" "$T/race/link" <<'PY' &
import ctypes, sys
libc = ctypes.CDLL(None, use_errno=True)
a, b = (p.encode() for p in sys.argv[1:3])
while True:
    libc.renameat2(-100, a, -100, b, 2)  # AT_FDCWD, RENAME_EXCHANGE
PY
SWAPPER=$!
REFUSED=0
STARTED=0
for i in $(seq 300); do
  "$VS" dev --ro-bind "$T/race" --bind "$T/race/sub" -- sh -c "echo x > $T/race/sub/w$i" 2> /dev/null
  if [ $? = 125 ]; then REFUSED=$((REFUSED + 1)); else STARTED=$((STARTED + 1)); fi
done
kill "$SWAPPER"
wait "$SWAPPER" 2> /dev/null
check "a link exchanged with it as it starts: nothing written outside" "0" "$(ls -A "$T/outside2" | wc -l | tr -d ' ')"
if [ "$REFUSED" -gt 0 ] && [ "$STARTED" -gt 0 ]; then
  ok "the exchange met both ($REFUSED starts saw the link and were refused, $STARTED started)"
else
  bad "the exchange did not race the starts ($REFUSED refused, $STARTED started)"
fi

# refused, never run
RAN="$T/ran"
for refused in / /proc /dev /sys /run /run/user/1000 relative "$T/proj/../other" "$T/proj/"; do
  rm -f "$RAN"
  "$VS" dev --bind "$refused" -- touch "$RAN" 2> /dev/null
  check "refused: $refused" "125 notrun" "$? $([ -e "$RAN" ] && echo ran || echo notrun)"
done
"$VS" dev --bind "$T/nowhere" -- touch "$RAN" 2> /dev/null
check "a directory that is not there" "125" "$?"
"$VS" dev --max-file-size nonsense -- true 2> /dev/null
check "a size that is not one" "125" "$?"
"$VS" dev -- 2> /dev/null
check "no command" "125" "$?"
"$VS" dev -- /nonexistent/program 2> /dev/null
check "a command that is not there" "1" "$([ $? -ne 0 ] && echo 1 || echo 0)"

# a preview of an app that is not installed (vibeos-sandbox run with a project's directories and declared permissions):
# on a session bus of its own, with the document portal and the permission store as the system has them, if it has
if command -v dbus-run-session > /dev/null && command -v xdg-dbus-proxy > /dev/null &&
   XDG_DATA_HOME="$T/data" dbus-run-session -- "$VS" run top.example.probe -- true > /dev/null 2>&1; then
  preview () { XDG_DATA_HOME="$T/data" dbus-run-session -- "$VS" run --ro-bind "$T/proj" --chdir "$T/proj" "$@" 2> /dev/null; }
  check "a preview starts in the project" "$T/proj" "$(preview --declared "" top.example.prev -- pwd)"
  check "and reads it" "source" "$(preview --declared "" top.example.prev -- cat file.txt)"
  check "a directory not named is not there" "gone" \
    "$(preview --declared "" top.example.prev -- sh -c "[ -e $T/other/secret.txt ] && echo seen || echo gone")"
  check "the project is read-only" "gone" \
    "$(preview --declared "" top.example.prev -- sh -c "echo x > $T/proj/p 2> /dev/null; [ -e $T/proj/p ] && echo seen || echo gone")"
  check "nothing declared: no network" "lo" \
    "$(preview --declared "" top.example.prev -- sh -c "tail -n +3 /proc/net/dev | cut -d: -f1 | tr -d ' ' | tr '\n' ' ' | sed 's/ *\$//'")"
  check "network declared: more than the loopback" "yes" \
    "$(preview --declared "network" top.example.prev -- sh -c "[ \$(tail -n +3 /proc/net/dev | wc -l) -gt 1 ] && echo yes || echo no")"
  XDG_DATA_HOME="$T/data" dbus-run-session -- "$VS" run --declared root top.example.prev -- touch "$RAN" 2> /dev/null
  check "a permission that is not one" "125 notrun" "$? $([ -e "$RAN" ] && echo ran || echo notrun)"
else
  echo "skip  previews: no session bus tools here"
fi

echo
echo "$PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
