#!/bin/sh
# stop.sh: end the running session with gvxctl stop; passes when no process of the session
# is left and run/ holds nothing of it (but its directories and the session lock)
. "$(dirname "$0")/lib.sh"
session_running || fail "no session is running"
"$GVXCTL" stop >/dev/null 2>&1 || fail "gvxctl stop failed"
wait_for 60 "session ended" sh -c "! '$GVXCTL' status" || fail "gvxctl status still reports a session"
# a process whose program is in the install (the guest's show Solaris names in ps)
gvx=$(cd "$GVX_HOME" && pwd -P)
for p in $(ps -u "$(id -u)" -o pid=); do
    if [ -d /proc/$p ]; then exe=$(readlink /proc/$p/exe 2>/dev/null)
    else exe=$(ps -o comm= -p "$p" 2>/dev/null); fi
    case $exe in "$gvx"/*) fail "a process of the session is left: $p $exe" ;; esac
done
left=$(find "$GVX_HOME/run" ! -type d ! -name session.lock | wc -l)
[ "$left" -eq 0 ] || fail "$left files left in run/: $(find "$GVX_HOME/run" ! -type d ! -name session.lock | head -n 5)"
pass "the session ended, nothing of it left running"
