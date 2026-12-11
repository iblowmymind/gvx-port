#!/bin/sh
# sds.sh: the SDS services of an install with sds = true that booted before.  Starts a
# session and checks: fixval ran for this release (data/port-services/fixval.stamp), the
# File Service's server px2.v2 runs, gvxctl fileservice reaches 58adm's prompt and
# "Show Server" answers, Quit ends it; then stops the session; then gvxctl fileservice
# without a session (the network services started for it, and stopped after it).  (Without a Clearinghouse
# "Show Server" answers with a failure, "Show Server : ..."; that is an answer.  With a
# registered server it lists the server, "Full Name: ...".)  data-root.sh afterwards checks
# that the files fixval stamped are in data/sds, not data/root.
. "$(dirname "$0")/lib.sh"
need xdotool tmux
rel=$(basename "$(cd "$GVX_HOME/releases/current" && pwd -P)")
start_session
wait_for 1200 "logon sheet" has_window "Logon Option Sheet" || fail "no logon sheet"
[ "$(cat "$GVX_HOME/data/port-services/fixval.stamp" 2>/dev/null)" = "$rel" ] ||
    fail "fixval.stamp does not name release $rel"
pgrep -u "$(id -u)" -f 'px2\.v2' >/dev/null || fail "px2.v2 is not running"
pass "fixval ran for $rel, px2.v2 runs"

# 58adm on a terminal of its own (it completes commands as they are typed: one key at a time)
T="tmux -L gvx-sds-test.$$"
$T new-session -d -s fs -x 120 -y 40 "'$GVXCTL' fileservice; echo FS-EXIT \$?; sleep 600"
screen() { $T capture-pane -p -t fs 2>/dev/null; }
prompt() { screen | grep -v '^$' | tail -n 1 | grep -q '^>$'; }
keys() {
    for k in $(echo "$1" | sed 's/./& /g; s/   / Space /g'); do $T send-keys -t fs "$k"; sleep 0.4; done
    $T send-keys -t fs Enter
}
if ! wait_for 60 "58adm's prompt" prompt; then screen; $T kill-server; fail "no prompt from 58adm"; fi
keys "Show Server"
answer='^Show Server :|^Full Name:'
if ! wait_for 60 "Show Server answered" sh -c "$T capture-pane -p -t fs | grep -Eq '$answer'"; then
    screen; $T kill-server; fail "Show Server gave no answer"
fi
screen | grep -E "$answer" | sed 's/^/  /'
wait_for 30 "prompt" prompt || true
keys "Quit"
if ! wait_for 30 "58adm ended" sh -c "$T capture-pane -p -t fs | grep -q '^FS-EXIT 0'"; then
    screen; $T kill-server; fail "58adm did not end with Quit"
fi
$T kill-server
pass "gvxctl fileservice: prompt, Show Server, Quit"
"$(dirname "$0")/stop.sh" || exit 1

# without a session: gvxctl fileservice starts the network services for 58adm alone and
# stops them when it ends
$T new-session -d -s fs -x 120 -y 40 "'$GVXCTL' fileservice; echo FS-EXIT \$?; sleep 600"
if ! wait_for 120 "58adm's prompt (no session)" prompt; then screen; $T kill-server; fail "no prompt from 58adm"; fi
session_running || { $T kill-server; fail "no session while 58adm runs"; }
keys "Quit"
if ! wait_for 60 "58adm ended" sh -c "$T capture-pane -p -t fs | grep -q '^FS-EXIT 0'"; then
    screen; $T kill-server; fail "58adm did not end with Quit"
fi
$T kill-server
"$(dirname "$0")/clean.sh" 15 || exit 1
pass "SDS services"
