#!/bin/sh
# clean.sh [SECONDS] [IPC-SNAPSHOT]: within SECONDS (default 15) nothing of a session is
# left: no process whose program is in the install, no file in run/ but the session lock,
# and (given a snapshot from snapshot.sh) no System V IPC object that was not there before
. "$(dirname "$0")/lib.sh"
limit=${1:-15}
gvx=$(cd "$GVX_HOME" && pwd -P)
procs() {
    for p in $(ps -u "$(id -u)" -o pid=); do
        if [ -d /proc/$p ]; then exe=$(readlink /proc/$p/exe 2>/dev/null)
        else exe=$(ps -o comm= -p "$p" 2>/dev/null); fi
        case $exe in "$gvx"/*) echo "$p $exe" ;; esac
    done
}
runfiles() { find "$GVX_HOME/run" ! -type d ! -name session.lock; }
nothing_left() { [ -z "$(procs)" ] && [ -z "$(runfiles)" ]; }
if ! wait_for "$limit" "nothing of the session left" nothing_left; then
    procs | sed 's/^/  process: /'
    runfiles | sed 's/^/  run\/: /'
    fail "the session left something after $limit s"
fi
if [ -n "$2" ]; then
    ipcs -m 2>/dev/null | awk -v u="$(id -un)" '$3 == u { print "shm", $1, $2, $5 }' | LC_ALL=C sort >"$WORK/ipc.now"
    ipcs -s 2>/dev/null | awk -v u="$(id -un)" '$3 == u { print "sem", $1, $2 }' | LC_ALL=C sort >>"$WORK/ipc.now"
    new=$(comm -13 "$WORK/$2.ipc" "$WORK/ipc.now")
    [ -z "$new" ] || fail "System V IPC objects left: $new"
fi
pass "nothing of the session is left"
