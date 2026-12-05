#!/bin/sh
# owner-secret.sh SRC: secret.js against files of the test's own (owner-secret.js)
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
cp "$src/secret.js" "$t/secret.js"
cp "$here/owner-secret.js" "$t/test.js"
GIO_USE_VFS=local gjs -m "$t/test.js"
