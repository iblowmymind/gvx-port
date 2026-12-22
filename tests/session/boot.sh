#!/bin/sh
# boot.sh first|second: start a session and wait for the logon sheet.
#   first   a fresh install (no data/ns): every application in newAppls is loaded into the
#           system volume (the merged view's newAppls, the base release's and the SDS
#           variant's), then the logon sheet
#   second  an install that booted before: no application is loaded again
# The session is left running for logon.sh; stop it with stop.sh.
. "$(dirname "$0")/lib.sh"
command -v xdotool >/dev/null 2>&1 || need xwininfo
kind=${1:?usage: boot.sh first|second}
log=$GVX_HOME/logs/install.log
loaded() { _n=$(grep -c 'copied into loader' "$log" 2>/dev/null); echo "${_n:-0}"; }

case $kind in
first)
    [ -e "$GVX_HOME/data/ns" ] && fail "not a fresh install: $GVX_HOME/data/ns exists"
    apps=$("$GVXCTL" sh -c 'ls /opt/XSoft/GVX/newAppls' | wc -l)
    [ "$apps" -gt 0 ] || fail "no applications in newAppls"
    say "first boot: $apps applications to load"
    limit=5400 ;;
second)
    [ -d "$GVX_HOME/data/ns" ] || fail "the install has not booted before"
    apps=0
    limit=1200 ;;
*) fail "usage: boot.sh first|second" ;;
esac
before=$(loaded)
start_session
t0=$(date +%s)
# (a session that ended, GlobalView having crashed or refused to start, will show none)
booted_or_ended() { has_window "Logon Option Sheet" || ! session_running; }
wait_for "$limit" "boot over" booted_or_ended ||
    fail "no logon sheet after $limit s (see $GVX_HOME/logs)"
if ! has_window "Logon Option Sheet"; then
    crash=$GVX_HOME/logs/XWSCrashSummary
    [ -f "$crash" ] && sed -n '/^Xlib:/p; /^reason for crash:/,/^thread stack trace:/p' "$crash" | grep -vE '^(=+|thread.*)?$'
    fail "the session ended after $(( $(date +%s) - t0 )) s without a logon sheet (see $GVX_HOME/logs)"
fi
say "$(( $(date +%s) - t0 )) s to the logon sheet"
now=$(loaded)
# (GlobalView starts install.log afresh when it boots)
[ "$now" -ge "$before" ] && n=$((now - before)) || n=$now
[ "$n" -eq "$apps" ] || fail "$n applications loaded, expected $apps"
left=$("$GVXCTL" sh -c 'ls /opt/XSoft/GVX/newAppls' | wc -l)
[ "$left" -eq 0 ] || fail "$left applications left in newAppls"
pass "$kind boot: logon sheet, $apps applications loaded"
