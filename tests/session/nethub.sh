#!/bin/sh
# nethub.sh: two installs on one computer share the bundled NetHub.  The session of the
# first install (GVX_HOME) starts the hub; a second install (GVX_HOME2, with sds = true)
# runs gvxctl fileservice without a session, which starts its network services and joins
# the hub as a client.  Frames go both ways: each xnskernel logs the largest frame it
# received.  When the first session ends the hub is gone and its port is free.
# (Not xnstime: every xnskernel answers time requests on its own loopback, so an answer
# says nothing about the hub.)
. "$(dirname "$0")/lib.sh"
need xdotool tmux nc
[ -n "$GVX_HOME2" ] || fail "GVX_HOME2: a second install (with sds = true) is needed"
G2=$GVX_HOME2/bin/gvxctl
[ -x "$G2" ] || G2=$GVX_HOME2/releases/current/port-services/bin/gvxctl
cfg=$("$GVXCTL" config show)
port=$(echo "$cfg" | sed -n '/^\[nethub\]/,/^\[/s/^port = //p')
listen=$(echo "$cfg" | sed -n '/^\[nethub\]/,/^\[/s/^listen = "\(.*\)"/\1/p')
echo "$cfg" | grep -q '^backend = "nethub"' || fail "backend is not nethub in $GVX_HOME"
"$G2" config show | grep -q '^backend = "nethub"' || fail "backend is not nethub in $GVX_HOME2"
if nc -z "$listen" "$port" 2>/dev/null; then fail "port $port is taken before the test"; fi

# what a log gained since its size was recorded
size() { wc -c 2>/dev/null <"$1" || echo 0; }
since() { tail -c +"$(( $2 + 1 ))" "$1" 2>/dev/null; }
L1=$GVX_HOME/logs L2=$GVX_HOME2/logs
c1=$(size "$L1/gvxctl.log") x1=$(size "$L1/xnskernel.log")
c2=$(size "$L2/gvxctl.log") x2=$(size "$L2/xnskernel.log")

start_session
wait_for 1200 "logon sheet" has_window "Logon Option Sheet" || fail "no logon sheet"
since "$L1/gvxctl.log" "$c1" | grep -q 'XNS: NetHub on' || fail "the first session did not start the hub"
pgrep -u "$(id -u)" -x nethub >/dev/null || fail "no nethub process"
pass "the first session runs the hub on $listen:$port"

T="tmux -L gvx-nethub-test.$$"
$T new-session -d -s fs -x 120 -y 40 "GVX_HOME='$GVX_HOME2' '$G2' fileservice; echo FS-EXIT \$?; sleep 600"
screen() { $T capture-pane -p -t fs 2>/dev/null; }
prompt() { screen | grep -v '^$' | tail -n 1 | grep -q '^>$'; }
if ! wait_for 300 "58adm's prompt (second install)" prompt; then screen; $T kill-server; fail "no prompt from 58adm"; fi
since "$L2/gvxctl.log" "$c2" | grep -q 'taken (another install.s hub): joining it as a client' ||
    { $T kill-server; fail "the second install did not join the hub as a client"; }
rx() { since "$1" "$2" | grep -q 'largest frame received'; }
wait_for 120 "the second install received frames" rx "$L2/xnskernel.log" "$x2" ||
    { $T kill-server; fail "the second install's xnskernel received nothing"; }
wait_for 120 "the first install received frames" rx "$L1/xnskernel.log" "$x1" ||
    { $T kill-server; fail "the first install's xnskernel received nothing"; }
since "$L2/xnskernel.log" "$x2" | grep 'largest frame received' | tail -n 1 | sed 's/^/  second: /'
since "$L1/xnskernel.log" "$x1" | grep 'largest frame received' | tail -n 1 | sed 's/^/  first: /'
pass "frames go both ways through the hub"

$T send-keys -t fs Q; sleep 0.4; $T send-keys -t fs u; sleep 0.4; $T send-keys -t fs i; sleep 0.4
$T send-keys -t fs t; sleep 0.4; $T send-keys -t fs Enter
if ! wait_for 60 "58adm ended" sh -c "$T capture-pane -p -t fs | grep -q '^FS-EXIT 0'"; then
    screen; $T kill-server; fail "58adm did not end with Quit"
fi
$T kill-server
GVX_HOME=$GVX_HOME2 "$(dirname "$0")/clean.sh" 15 || exit 1
"$(dirname "$0")/stop.sh" || exit 1
wait_for 15 "the hub gone" sh -c "! pgrep -u $(id -u) -x nethub >/dev/null" || fail "nethub still runs"
if nc -z "$listen" "$port" 2>/dev/null; then fail "port $port is still taken"; fi
pass "nethub: two installs, the second a client; the hub ended with the first session"
