#!/bin/sh
# atoll-session's journald drop-in: on a root that also has Mobian's one-week age limit, systemd's merged journald
# configuration ends with no age limit (systemd-analyze cat-config, which reads the drop-ins in systemd's order).
#
# journald.sh [DIR|PKG.deb]  the drop-in in DIR (system/ next to tests/ by default), or as the .deb installs it
#                            (unpacked with ar and tar, no dpkg needed)
set -eu

DROPIN=usr/lib/systemd/journald.conf.d/zz-atoll-keep-earlier-boots.conf

here=$(cd "$(dirname "$0")" && pwd)
FAILS=0
ok() { echo "  ok: $*"; }
fail() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }

src=${1:-$here/../system}
command -v systemd-analyze >/dev/null || { echo "journald.sh: needs systemd-analyze (package systemd)" >&2; exit 2; }

t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
mkdir -p "$t/root/etc/systemd/journald.conf.d" "$t/root/usr/lib/systemd/journald.conf.d"

case $src in
*.deb)
	src=$(cd "$(dirname "$src")" && pwd)/$(basename "$src")
	(cd "$t/root" && m=$(ar t "$src" | grep '^data\.tar') && case $m in
		*.xz) ar p "$src" "$m" | tar -xJ ;;
		*.zst) ar p "$src" "$m" | zstd -dc | tar -x ;;
		*) ar p "$src" "$m" | tar -x ;;
		esac)
	;;
*)
	cp "$src/zz-atoll-keep-earlier-boots.conf" "$t/root/$DROPIN"
	;;
esac

echo "journald drop-in ($src)"
[ -f "$t/root/$DROPIN" ] && ok "/$DROPIN is there" || fail "no /$DROPIN"

last() { systemd-analyze --root="$t/root" cat-config systemd/journald.conf 2>/dev/null |
	sed -n 's/^MaxRetentionSec=//p' | tail -n 1; }
[ "$(last)" = 0 ] && ok "alone: MaxRetentionSec=0" || fail "alone: MaxRetentionSec is '$(last)'"
# Mobian's, where mobian-tweaks-common puts it
printf '[Journal]\nMaxRetentionSec=1week\n' > "$t/root/etc/systemd/journald.conf.d/journal-max-retention.conf"
[ "$(last)" = 0 ] && ok "after Mobian's one-week limit: MaxRetentionSec=0" ||
	fail "with Mobian's limit: MaxRetentionSec is '$(last)'"

[ $FAILS = 0 ] || { echo "$FAILS failed"; exit 1; }
echo "all passed"
