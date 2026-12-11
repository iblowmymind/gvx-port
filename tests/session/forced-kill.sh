#!/bin/sh
# forced-kill.sh supervisor|both|gvxpackage: start a session on an install that booted
# before, wait for the logon sheet, then
#   supervisor   kill -9 gvxctl (the watchdog ends the session)
#   both         kill -9 gvxctl and its watchdog together, then gvxctl status (which
#                cleans up after them)
#   gvxpackage   kill -9 GlobalView's main process (the session ends)
# Passes when nothing of the session is left within 15 s (clean.sh).
. "$(dirname "$0")/lib.sh"
need xdotool
mode=${1:?usage: forced-kill.sh supervisor|both|gvxpackage}
"$(dirname "$0")/snapshot.sh" forced >/dev/null
start_session
wait_for 1200 "logon sheet" has_window "Logon Option Sheet" || fail "no logon sheet"
sup=$(sed -n 's/.*"supervisor": *\([0-9]*\).*/\1/p' "$GVX_HOME/run/session.json")
wd=$(cat "$GVX_HOME/run/watchdog" 2>/dev/null)
[ -n "$sup" ] && [ -n "$wd" ] || fail "no supervisor or watchdog in run/"
case $mode in
supervisor)
    kill -9 "$sup" ;;
both)
    kill -9 "$sup" "$wd"
    sleep 1
    "$GVXCTL" status ;;
gvxpackage)
    gvx=$(cd "$GVX_HOME" && pwd -P)
    main=
    for p in $(pgrep -u "$(id -u)" -o -f 'GVX//*system/bin/GVXPackage'); do main=$p; done
    [ -n "$main" ] || fail "no GVXPackage process"
    say "GVXPackage $main"
    kill -9 "$main" ;;
*) fail "usage: forced-kill.sh supervisor|both|gvxpackage" ;;
esac
"$(dirname "$0")/clean.sh" 15 forced || exit 1
"$GVXCTL" status >/dev/null && fail "gvxctl status still reports a session"
pass "forced kill ($mode)"
