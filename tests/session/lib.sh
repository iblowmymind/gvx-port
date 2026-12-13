# lib.sh - helpers of the session tests (sourced; POSIX sh).
#
# The session tests drive a real GlobalView session of an installed release: they need an
# install (GVX_HOME, default $HOME/GlobalView), an X server with a window manager on
# $DISPLAY, and xdotool and xwininfo.  They are not part of the unit tests (packaging/Makefile).

GVX_HOME=${GVX_HOME:-$HOME/GlobalView}
GVXCTL=$GVX_HOME/bin/gvxctl
[ -x "$GVXCTL" ] || GVXCTL=$GVX_HOME/releases/current/port-services/bin/gvxctl
WORK=${GVX_TEST_WORK:-${TMPDIR:-/tmp}/gvx-session-test.$(id -u)}
mkdir -p "$WORK"

say() { printf '%s %s\n' "$(date +%H:%M:%S)" "$*"; }
fail() { say "FAIL: $*"; exit 1; }
pass() { say "PASS: $*"; }

need() {
    for t in "$@"; do command -v "$t" >/dev/null 2>&1 || fail "$t is not installed"; done
}

# wait_for SECONDS WHAT COMMAND...: run COMMAND every 2 s until it succeeds
wait_for() {
    _wf_end=$(( $(date +%s) + $1 )) _wf_what=$2
    shift 2
    until "$@" >/dev/null 2>&1; do
        [ "$(date +%s)" -lt "$_wf_end" ] || return 1
        sleep 2
    done
    say "$_wf_what"
}

# window NAME: the id of a visible window whose name contains NAME (with xwininfo where
# there is no xdotool, as on macOS: enough to wait for a window, not to click in one)
window() {
    if command -v xdotool >/dev/null 2>&1; then
        xdotool search --onlyvisible --name "$1" 2>/dev/null | head -n 1
        return
    fi
    for _w in $(xwininfo -root -tree 2>/dev/null | grep -F "\"$1" | awk '{print $1}'); do
        xwininfo -id "$_w" 2>/dev/null | grep -q 'Map State: IsViewable' && { echo "$_w"; return; }
    done
}
has_window() { [ -n "$(window "$1")" ]; }

# origin WINDOW: X and Y, WINDOW's upper-left corner on the screen (xdotool getwindowgeometry
# adds the frame's offset once more under some window managers: xfwm4, openbox)
origin() {
    X=$(xwininfo -id "$1" | awk '/Absolute upper-left X:/ {print $NF}')
    Y=$(xwininfo -id "$1" | awk '/Absolute upper-left Y:/ {print $NF}')
}

# click WINDOW X Y: a click at X,Y inside WINDOW (GlobalView acts on button release)
click() {
    origin "$1"
    xdotool mousemove $((X + $2)) $((Y + $3)) mousedown 1
    sleep 0.2
    xdotool mouseup 1
    sleep 0.3
}

# type_into WINDOW X Y TEXT: TEXT into the field at X,Y of WINDOW
type_into() {
    click "$1" "$2" "$3"
    xdotool type --delay 60 "$4"
}

session_running() { "$GVXCTL" status >/dev/null 2>&1; }

# start_session: a session in the background, its output in $WORK/session.out
start_session() {
    session_running && fail "a session is already running"
    "$GVXCTL" start --display "$DISPLAY" >"$WORK/session.out" 2>&1 &
    SESSION_PID=$!
    wait_for 120 "session started" session_running || fail "the session did not start"
}

stop_session() {
    "$GVXCTL" stop >/dev/null 2>&1
    wait_for 120 "session stopped" sh -c "! kill -0 ${SESSION_PID:-0} 2>/dev/null" ||
        fail "the session did not end"
    session_running && fail "gvxctl status still reports a session"
    return 0
}

