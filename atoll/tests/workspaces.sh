#!/bin/sh
# workspaces.sh: shell-atoll/workspaces.js, which resets the dynamic-workspaces and num-workspaces values that VibeOS's
# session (extension/stack.js) leaves in the user's dconf, and leaves values the user set otherwise (workspaces-test.js).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$(gjs -m "$here/workspaces-test.js" 2>&1) || { echo "$out"; echo "failed"; exit 1; }
echo "$out"
