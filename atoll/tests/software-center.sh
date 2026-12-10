#!/bin/sh
# software-center.sh [--apt]: GNOME Software is Atoll's software center for Flatpaks, and only for them.
#
# The files (no network): atoll-flatpak-defaults depends on gnome-software and its Flatpak plugin and conflicts with
# gnome-software-plugin-deb (the plugin that brings PackageKit and offers apt's packages and updates, which are VibeOS's
# System update); atoll-session needs the package; make-kit.sh's list keeps GNOME Software and its Flatpak plugin in the
# image and still removes the plugin for apt, and the System update's helper (retire list) only retires what apt can
# remove alone, which the dependency prevents.
# --apt (Debian sid with apt lists): apt's plan for the package installs no packagekit, and refuses plugin-deb with it.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..
FAILS=0
ok() { echo "  ok: $*"; }
fail() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }
ctl=$here/../debian/control
field() { awk -v p="$1" -v f="$2" '$1=="Package:"{c=($2==p)} c&&$1==f":"{v=$0; sub(/^[^:]*: */,"",v); while((getline l)>0 && l ~ /^[ \t]/){sub(/^[ \t]+/,"",l); v=v" "l} print v; exit}' "$ctl"; }

echo "debian/control:"
d=$(field atoll-flatpak-defaults Depends)
for p in flatpak gnome-software gnome-software-plugin-flatpak; do
	case ", $d," in *", $p,"*) ok "atoll-flatpak-defaults depends on $p" ;; *) fail "no Depends: $p" ;; esac
done
[ "$(field atoll-flatpak-defaults Conflicts)" = gnome-software-plugin-deb ] &&
	ok "conflicts with gnome-software-plugin-deb" || fail "no Conflicts: gnome-software-plugin-deb"
case "$(field atoll-session Depends)" in *"atoll-flatpak-defaults (= "*) ok "atoll-session depends on atoll-flatpak-defaults" ;; *) fail "atoll-session does not depend on atoll-flatpak-defaults" ;; esac

echo "the image kit:"
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
sh "$here/../image/make-kit.sh" "$t/kit"
l=$t/kit/ourapps-remove
for p in gnome-software gnome-software-common gnome-software-plugin-flatpak; do
	grep -qx "$p" "$l" && fail "$p is still on the removal list" || ok "$p stays in the image"
done
for p in gnome-software-plugin-deb gnome-software-plugin-fwupd gnome-software-plugin-snap gnome-core baobab; do
	grep -qx "$p" "$l" && ok "$p is still removed" || fail "$p is no longer removed"
done
# the packages of the role table's switched rows (session/apps; tests/apps.sh checks the table itself)
want=$(sed 's/#.*//' "$here/../session/apps" | awk '$2 == "switch" { n = split($3, p, ","); for (i = 1; i <= n; i++) print p[i] }' | grep -cxFf - "$root/image/kit/ourapps-remove" || true)
n=$(diff "$root/image/kit/ourapps-remove" "$l" | grep -c '^<' || true)
[ "$n" -eq "$want" ] && ok "$n lines fewer than VibeOS's list: the table's packages" || fail "$n lines differ, the table names $want"
for f in home-layout.json 90-rom-home.gschema.override 50-mobile.conf; do cmp -s "$root/image/kit/$f" "$t/kit/$f" && ok "$f as VibeOS's" || fail "$f differs"; done

if [ "${1:-}" = --apt ]; then
	echo "apt's plan (Debian's gnome-software 51):"
	p=$(apt-get -s install --no-install-recommends gnome-software gnome-software-plugin-flatpak | sed -n 's/^Inst \([^ ]*\).*/\1/p' | tr '\n' ' ')
	case " $p " in *" packagekit "*|*" gnome-software-plugin-deb "*) fail "plan has packagekit or the apt plugin: $p" ;; *) ok "no packagekit, no apt plugin: $p" ;; esac
fi
[ $FAILS -eq 0 ] && echo "all ok" || echo "$FAILS failed"
exit $FAILS
