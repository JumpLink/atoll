#!/bin/sh
# keyboard-inset-service.sh: the keyboard inset's D-Bus service (JumpLink/atoll#1, contract JumpLink/priel#7) on a
# session bus of its own: its interface is Priel's XML (tests/data), the Animation signal comes before Height, and
# registrations count per caller and end with the caller's bus connection. Needs gjs and dbus-run-session, no GNOME Shell.
# What it cannot show is how the windows move: that is the 6T's (see the pull request).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
exec dbus-run-session -- gjs -m "$here/keyboard-inset-service.js" "$here/data/eu.jumplink.Atoll.KeyboardInset1.xml"
