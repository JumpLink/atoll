#!/bin/sh
# mutter-close.sh: atoll/mobile-shell/patches/mutter applies to the mutter-mobile that build.sh pins, and with 0009 the
# size-changed handler 0005 adds does nothing once the window actor is destroyed. Without 0009 it asked the window for
# its display while the window actor was torn down, after meta_window_actor_dispose() had dropped the window, and
# GNOME Shell crashed when an app closed its window (a OnePlus 6T, 2026-12-04: three times in about 90 minutes). The
# checks first run with 0001-0008 and must fail there, so they see the bug. Ported from VibeOS's
# image/test/mutter-close-test.sh, for mutter-mobile only (Atoll builds no Debian mutter).
#
# mutter-close.sh   fetches mutter-mobile at build.sh's TAG and checks MUTTER_COMMIT, into $MUTTER_SRC_CACHE
#                   (default ~/.cache/atoll-test/mutter-mobile). Needs sh, git, tar, patch, awk and grep.
set -u
here=$(cd "$(dirname "$0")" && pwd)
B=$here/../mobile-shell/build.sh
P=$here/../mobile-shell/patches/mutter
TAG=$(sed -n 's/^TAG=//p' "$B")
COMMIT=$(sed -n 's/^MUTTER_COMMIT=//p' "$B")
URL=$(sed -n 's/^MUTTER_URL=//p' "$B")
FIX=0009-window-actor-wayland-don-t-sync-a-window-actor-that-is-torn-down.patch
C=${MUTTER_SRC_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/atoll-test/mutter-mobile}
W=$(mktemp -d "${TMPDIR:-/tmp}/atoll-mutter.XXXXXX"); trap 'rm -rf "$W"' EXIT
FAILS=0
[ -n "$TAG" ] && [ -n "$COMMIT" ] && [ -n "$URL" ] || { echo "FAIL: no TAG, MUTTER_COMMIT or MUTTER_URL in $B"; exit 1; }
mkdir -p "$C"

M=$C/$TAG
if [ ! -d "$M/.git" ]; then
	rm -rf "$M" && git init -q "$M" &&
		git -C "$M" fetch -q --depth 1 "$URL" "refs/tags/$TAG" &&
		git -C "$M" -c advice.detachedHead=false checkout -q FETCH_HEAD || { rm -rf "$M"; echo "FAIL: cannot fetch mutter-mobile $TAG"; exit 1; }
fi
[ "$(git -C "$M" rev-parse HEAD)" = "$COMMIT" ] || { echo "FAIL: $M is not mutter-mobile $TAG ($COMMIT)"; exit 1; }

[ "$(LC_ALL=C ls "$P" | grep '\.patch$')" = "$(cat "$P/series")" ] && echo "ok: series lists the patch files in order" ||
	{ echo "FAIL: series and the patch files differ"; FAILS=$((FAILS + 1)); }
[ "$(tail -1 "$P/series")" = "$FIX" ] || { echo "FAIL: $FIX is not the last patch"; exit 1; }

# apply DIR PATCH...: the patches from patches/mutter, in this order
apply() {
	d=$1; shift
	for p; do patch -d "$d" -s -N -p1 --no-backup-if-mismatch < "$P/$p" || { echo "  FAIL: $p does not apply"; return 1; }; done
}
# body FILE FUNCTION: the lines of FUNCTION's definition in FILE
body() { awk -v f="$2" '$0 ~ "^" f " \\(" { s = 1 } s { print } s && /^}/ { exit }' "$1"; }
# order TEXT A B...: TEXT has a line with A, after it one with B, and so on (fixed strings)
order() {
	t=$1; shift; n=0
	for s; do
		k=$(printf '%s\n' "$t" | awk -v n="$n" -v s="$s" 'NR > n && index($0, s) { print NR; exit }')
		[ -n "$k" ] || return 1; n=$k
	done
}
# the window actor's dispose marks it destroyed before it drops the window and before its children (the surface
# actors) are disposed; that is what makes is_destroyed() the right guard
premise() {
	d=$(body "$S/src/compositor/meta-window-actor.c" meta_window_actor_dispose)
	order "$d" 'priv->disposed = TRUE;' 'g_clear_object (&priv->window);' '->dispose (object);' &&
		body "$S/src/compositor/meta-window-actor.c" meta_window_actor_is_destroyed | grep -q 'return priv->disposed ||'
}
# the handler reaches the window: it adds a later through get_laters(), which asks the window for its display
reaches() {
	body "$WA" surface_size_changed | grep -q 'get_laters (self)' &&
		body "$WA" get_laters | grep -q 'meta_window_get_display (window)'
}
# the handler returns before get_laters() once the window actor is destroyed
guarded() {
	h=$(body "$WA" surface_size_changed)
	order "$h" 'if (meta_window_actor_is_destroyed (META_WINDOW_ACTOR (self)))' 'return;' 'get_laters (self)'
}
check() { l=$1; shift; if "$@"; then echo "  ok: $l"; else echo "  FAIL: $l"; FAILS=$((FAILS + 1)); fi; }

echo "mutter-mobile $TAG:"
S=$W/src; WA=$S/src/compositor/meta-window-actor-wayland.c
mkdir "$S" && git -C "$M" archive HEAD | tar -C "$S" -x || { echo "FAIL: cannot unpack mutter-mobile"; exit 1; }
check "meta_window_actor_dispose() marks the actor destroyed, then drops the window, then disposes the children" premise
if apply "$S" $(grep -v -x -F "$FIX" "$P/series"); then
	echo "  ok: the patches before 0009 apply"
	check "0005's size-changed handler asks the window for its display" reaches
	! guarded && echo "  ok: without 0009 it does so after the window is gone too" ||
		{ echo "  FAIL: the patches before 0009 already guard the handler"; FAILS=$((FAILS + 1)); }
	if apply "$S" "$FIX"; then
		echo "  ok: 0009 applies on top"
		check "with 0009 the handler returns before that once the window actor is destroyed" guarded
	else
		FAILS=$((FAILS + 1))
	fi
else
	FAILS=$((FAILS + 1))
fi
[ $FAILS = 0 ] && echo "all ok" || { echo "$FAILS failed"; exit 1; }
