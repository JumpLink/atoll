#!/bin/sh
# sshd-conf.sh CONF: data/vibeos-sshd.conf as this machine's sshd reads it (sshd -T: the settings it would run with),
# through a configuration of the test's own that includes it the way Debian's sshd_config does: root logs in by key
# only, others by key or password, OpenSSH's own number of tries per connection (6), and the per-source penalties
# on. Skipped (77) without sshd or ssh-keygen.
set -u
CONF=$1
SSHD=/usr/sbin/sshd
[ -x $SSHD ] && command -v ssh-keygen > /dev/null || { echo "sshd-conf: skipped: no sshd"; exit 77; }
# sshd wants its privilege separation directory, /run/sshd: a tmpfs of the test's own over /run, in a mount namespace
# of its own (and a user namespace when the test is not root)
if [ -z "${NS_SSHD_TEST_INSIDE:-}" ]; then
	command -v unshare > /dev/null || { echo "sshd-conf: skipped: no unshare"; exit 77; }
	[ "$(id -u)" = 0 ] && U=-m || U=-rm
	unshare $U true 2> /dev/null || { echo "sshd-conf: skipped: unshare $U cannot make a namespace here"; exit 77; }
	NS_SSHD_TEST_INSIDE=1 exec unshare $U sh "$0" "$@"
fi
mount -t tmpfs -o mode=755 none /run && mkdir -m 755 /run/sshd || { echo "sshd-conf: skipped: no tmpfs over /run"; exit 77; }
T=$(mktemp -d "${TMPDIR:-/tmp}/ns-sshd.XXXXXX") && [ -d "$T" ] || { echo "sshd-conf: no directory of its own"; exit 1; }
trap 'rm -rf -- "${T:?}"' EXIT
ssh-keygen -q -t ed25519 -N "" -f "$T/host" || exit 1
mkdir "$T/d"
cp "$CONF" "$T/d/50-vibeos.conf"
# what Debian's sshd_config has (no PasswordAuthentication, no MaxAuthTries), with a later line that would allow
# more: the drop-in is read first, and wins
printf 'Include %s/d/*.conf\nHostKey %s/host\nPidFile %s/pid\nPermitRootLogin yes\n' "$T" "$T" "$T" > "$T/sshd_config"
OUT=$($SSHD -T -f "$T/sshd_config" -C user=root,host=test,addr=192.0.2.9 2> "$T/err") ||
	{ echo "sshd-conf: sshd refused it:"; cat "$T/err"; exit 1; }
FAILED=
for want in "permitrootlogin without-password" "pubkeyauthentication yes" "passwordauthentication yes" \
	"maxauthtries 6"; do
	echo "$OUT" | grep -q -x -i "$want" || { echo "sshd-conf: no \"$want\" in sshd -T"; FAILED=1; }
done
# on: its penalties listed (each version lists its own), not "no"
echo "$OUT" | grep -q -i '^persourcepenalties .*authfail:' || { echo "sshd-conf: the per-source penalties are off"; FAILED=1; }
[ -z "$FAILED" ] || { echo "$OUT" | grep -i -E 'permitroot|pubkeyauth|passwordauth|maxauth|persource'; exit 1; }
echo "sshd-conf: ok ($($SSHD -V 2>&1 | head -n 1))"
