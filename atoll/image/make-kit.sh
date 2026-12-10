#!/bin/sh
# make-kit.sh DIR: Atoll's KIT for image/build-system.sh (KIT=DIR): VibeOS's image/kit, except that the GNOME apps of
# the roles session/apps switches stay in the image (the table's "switch" rows, with their companion packages).
# VibeOS's list removes them because VibeOS's own apps replace them; in Atoll's session GNOME's take the place of those
# (atoll-apps), and GNOME Software is the software center for Flatpaks (atoll-flatpak-defaults). gnome-software-plugin-deb
# (PackageKit, apt's packages and updates: the System update's job), -fwupd and -snap stay on the list. The list is
# filtered here instead of copied, so a VibeOS merge that changes it reaches Atoll without a conflict, and the packages
# come from the table, not from a second list.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
dir=${1:?usage: make-kit.sh DIR}
mkdir -p "$dir"
cp "$here"/../../image/kit/* "$dir/"
kept=$(mktemp)
trap 'rm -f "$kept"' EXIT
sed 's/#.*//' "$here/../session/apps" | awk '$2 == "switch" { n = split($3, p, ","); for (i = 1; i <= n; i++) if (p[i] != "-") print p[i] }' >"$kept"
grep -vxFf "$kept" "$here/../../image/kit/ourapps-remove" >"$dir/ourapps-remove" || true
