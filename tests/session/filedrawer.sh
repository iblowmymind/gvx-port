#!/bin/sh
# filedrawer.sh: Add File Drawer and Delete File Drawer in the File Service executive
# (gvxctl fileservice, 58adm) of an install with sds = true whose Clearinghouse is
# initialized and whose File Service has a volume online (Register Server, Install Service,
# Create Volume, Online Volume done before).  Starts a session unless one runs and waits for
# the Clearinghouse, then: Logon as the Clearinghouse administrator, Enable, File Service,
# Add File Drawer on the first volume with the administrator as owner (the owner's name
# must be validated within 10 seconds: courmux drops a Clearinghouse request after 15),
# Delete File Drawer, Quit.  The administrator's name and password come from
# GVX_TEST_CH_USER (default Admin) and GVX_TEST_CH_PASSWORD; without the password the test
# is skipped.
. "$(dirname "$0")/lib.sh"
need xdotool tmux
CHUSER=${GVX_TEST_CH_USER:-Admin}
if [ -z "$GVX_TEST_CH_PASSWORD" ]; then say "SKIP: GVX_TEST_CH_PASSWORD is not set"; exit 0; fi
CHLOG=$GVX_HOME/logs/Clearinghouse_Service.log
drawer=GvxTest$$

started=
if ! session_running; then
    before=$(cat "$CHLOG" 2>/dev/null | wc -l)
    start_session
    started=1
    chs_up() { tail -n +"$((before + 1))" "$CHLOG" 2>/dev/null | grep -q 'functions are now available'; }
    wait_for 1200 "Clearinghouse available" chs_up || fail "the Clearinghouse did not become available"
fi

T="tmux -L gvx-fd-test.$$"
$T new-session -d -s fs -x 160 -y 50 "'$GVXCTL' fileservice; echo FS-EXIT \$?; sleep 600"
screen() { $T capture-pane -p -t fs 2>/dev/null; }
last() { screen | grep -v '^$' | tail -n 1; }
# 58adm completes commands as they are typed: one key at a time
cmd() {
    for k in $(echo "$1" | sed 's/./& /g; s/   / Space /g'); do $T send-keys -t fs "$k"; sleep 0.3; done
    $T send-keys -t fs Enter
}
line() { $T send-keys -t fs "$1" Enter; }
bail() { screen; $T kill-server; [ -z "$started" ] || "$GVXCTL" stop >/dev/null 2>&1; fail "$*"; }
shows() { screen | grep -q "$1"; }

wait_for 60 "58adm's prompt" sh -c "$T capture-pane -p -t fs | grep -v '^\$' | tail -n 1 | grep -q '^>\$'" ||
    bail "no prompt from 58adm"
cmd Logon
wait_for 10 "user name prompt" shows 'User name:' || bail "no user name prompt"
line "$CHUSER"
wait_for 10 "password prompt" shows 'Password:' || bail "no password prompt"
line "$GVX_TEST_CH_PASSWORD"
wait_for 60 "logged on" sh -c "$T capture-pane -p -t fs | grep -v '^\$' | tail -n 1 | grep -q '^>\$'" ||
    bail "Logon did not return to the prompt"
cmd Enable
wait_for 30 "enabled" sh -c "$T capture-pane -p -t fs | grep -v '^\$' | tail -n 1 | grep -q '^!\$'" ||
    bail "Enable failed"
cmd "File Service"
wait_for 30 "File Service commands" sh -c "$T capture-pane -p -t fs | grep -v '^\$' | tail -n 1 | grep -q '^FS!\$'" ||
    bail "no FS! prompt"

cmd "Add File Drawer"
wait_for 30 "volume choice" shows 'Enter choice number:' || bail "Add File Drawer offers no volume"
$T send-keys -t fs Enter
wait_for 10 "drawer name prompt" shows 'File drawer name:' || bail "no file drawer name prompt"
line "$drawer"
wait_for 10 "owner prompt" shows "Owner's name:" || bail "no owner prompt"
t0=$(date +%s)
line "$CHUSER"
validated() { screen | grep -q 'Page limit' || screen | grep -q 'could not be validated'; }
wait_for 60 "owner's name answered" validated || bail "no answer to the owner's name"
dt=$(( $(date +%s) - t0 ))
shows 'could not be validated' && bail "the owner's name $CHUSER could not be validated (after $dt s)"
[ "$dt" -le 10 ] || bail "the owner's name took $dt s to validate (courmux gives up after 15)"
say "owner validated in $dt s"
$T send-keys -t fs Enter     # page limit: the default
wait_for 60 "drawer added" shows '^Done\.' || bail "Add File Drawer did not finish"
pass "Add File Drawer $drawer"

before_del=$(screen | grep -c '^Done\.')
cmd "Delete File Drawer"
wait_for 30 "volume choice" sh -c "$T capture-pane -p -t fs | grep -v '^\$' | tail -n 1 | grep -q 'Enter choice number:'" ||
    bail "Delete File Drawer offers no volume"
$T send-keys -t fs Enter
wait_for 10 "drawer name prompt" sh -c "$T capture-pane -p -t fs | grep -v '^\$' | tail -n 1 | grep -q 'File drawer name:'" ||
    bail "no file drawer name prompt"
line "$drawer"
deleted() { [ "$(screen | grep -c '^Done\.')" -gt "$before_del" ] || screen | grep -q 'not found'; }
# (58adm may ask for a confirmation: answer yes)
for i in 1 2 3 4 5 6 7 8 9 10; do
    deleted && break
    last | grep -qi 'confirm\|(y/n)\|yes' && line y
    sleep 3
done
shows 'specified file drawer was not found' && bail "Delete File Drawer did not find $drawer"
deleted || bail "Delete File Drawer did not finish"
pass "Delete File Drawer $drawer"

cmd Quit
wait_for 30 "58adm ended" sh -c "$T capture-pane -p -t fs | grep -q '^FS-EXIT'" || bail "58adm did not end with Quit"
$T kill-server
if [ -n "$started" ]; then "$(dirname "$0")/stop.sh" || exit 1; fi
pass "File Service: Add and Delete File Drawer"
