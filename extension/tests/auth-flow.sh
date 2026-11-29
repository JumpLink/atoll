#!/bin/sh
# auth-flow.sh SRC: authflow.js with stand-ins for polkit, the lock screen and the views (auth-flow.js), and the real
# secret.js and l10n.js
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
cp "$src/authflow.js" "$src/secret.js" "$src/l10n.js" "$t/"
cp "$here/auth-flow.js" "$t/test.js"
GIO_USE_VFS=local gjs -m "$t/test.js"
