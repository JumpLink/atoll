#!/bin/sh
# language-follow.sh SRC: language.js against stand-ins of the shell's environment, its polkit agent and the session
# bus's vibeos.Locale.Changed (language.js beside it)
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
cp "$src/language.js" "$t/language.js"
cp "$here/language-follow.js" "$t/test.js"
gjs -m "$t/test.js"
