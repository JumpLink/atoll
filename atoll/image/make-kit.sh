#!/bin/sh
# make-kit.sh DIR: Atoll's KIT for image/build-system.sh (KIT=DIR): VibeOS's image/kit, except that GNOME Software and
# its Flatpak plugin stay in the image. VibeOS's list removes them because VibeOS's own Software is its store; in Atoll
# GNOME Software is the software center for Flatpaks (atoll-flatpak-defaults). gnome-software-plugin-deb (PackageKit,
# apt's packages and updates: the System update's job), -fwupd and -snap stay on the list. The list is filtered here
# instead of copied, so a VibeOS merge that changes it reaches Atoll without a conflict.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
dir=${1:?usage: make-kit.sh DIR}
mkdir -p "$dir"
cp "$here"/../../image/kit/* "$dir/"
grep -vxE 'gnome-software|gnome-software-common|gnome-software-plugin-flatpak' "$here/../../image/kit/ourapps-remove" >"$dir/ourapps-remove"
