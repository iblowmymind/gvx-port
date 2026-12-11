#!/bin/sh
# run.sh: the session tests of a fresh install, in order (about half an hour):
#   snapshot, first boot, logon, stop, second boot, logon, stop, data/root, snapshot, compare
# Needs: a fresh install in GVX_HOME (no data/ns), $DISPLAY with a window manager, xdotool,
# GVX_TEST_PASSWORD.  Run as the user who installed GlobalView.
here=$(cd "$(dirname "$0")" && pwd)
. "$here/lib.sh"
need xdotool xwininfo ipcs
set -e
"$here/snapshot.sh" before
"$here/boot.sh" first
"$here/logon.sh"
"$here/stop.sh"
"$here/boot.sh" second
"$here/logon.sh"
"$here/stop.sh"
"$here/snapshot.sh" after
"$here/data-root.sh"
"$here/compare.sh" before after
pass "all session tests"
