#!/bin/sh
# check-image.sh IMAGE [SESSION]: what Atoll's system image has beyond VibeOS's, read from the file system itself
# (mounted read-only; needs root, and asks sudo for it). SESSION: the default session, ATOLL_DEFAULT_SESSION or vibeos.
#   - Atoll's packages (atoll-apps too), VibeOS's session and mobile shell, GNOME Software and its Flatpak plugin, GNOME
#     Web and Firefox ESR installed
#   - the session files of atoll and of VibeOS, and the user's default session as asked
#   - Atoll's apt source, and the Flathub and FlatPark remotes in the system installation (atoll-flatpak-defaults's
#     postinst adds them while the image is built)
set -eu
IMG=${1:?usage: check-image.sh IMAGE [SESSION]}
SESSION=${2:-${ATOLL_DEFAULT_SESSION:-vibeos}}
[ "$(id -u)" = 0 ] || exec sudo -n sh "$0" "$IMG" "$SESSION"
M=$(mktemp -d)
trap 'umount "$M" 2>/dev/null || true; rmdir "$M"' EXIT
mount -o loop,ro,noload "$IMG" "$M"
FAILS=0
ok() { echo "  ok: $*"; }
fail() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }
status() { dpkg-query --admindir="$M/var/lib/dpkg" -W -f '${db:Status-Abbrev}' "$1" 2>/dev/null || true; }

for p in atoll-session gnome-shell-extension-atoll atoll-flatpak-defaults atoll-archive-keyring atoll-apps vibeos-session \
	vibeos-mobile-shell gnome-software gnome-software-plugin-flatpak epiphany-browser firefox-esr; do
	if [ "$(status "$p")" = "ii " ]; then ok "$p installed ($(dpkg-query --admindir="$M/var/lib/dpkg" -W -f '${Version}' "$p"))"; else fail "$p is not installed"; fi
done
for s in atoll vibeos; do
	if [ -f "$M/usr/share/wayland-sessions/$s.desktop" ]; then ok "/usr/share/wayland-sessions/$s.desktop"; else fail "no /usr/share/wayland-sessions/$s.desktop"; fi
done
if grep -qx "Session=$SESSION" "$M/var/lib/AccountsService/users/user" 2>/dev/null; then ok "the user's default session: $SESSION"; else fail "the user's default session is not $SESSION"; fi
if grep -q '^URIs: ' "$M/etc/apt/sources.list.d/atoll.sources" 2>/dev/null; then ok "Atoll's apt source"; else fail "no /etc/apt/sources.list.d/atoll.sources"; fi
for r in flathub flatpark; do
	if grep -q "^\[remote \"$r\"\]" "$M/var/lib/flatpak/repo/config" 2>/dev/null; then ok "Flatpak remote $r"; else fail "no Flatpak remote $r in /var/lib/flatpak/repo/config"; fi
done
[ "$FAILS" = 0 ] || { echo "check-image: $FAILS failed" >&2; exit 1; }
echo "check-image: all ok"
