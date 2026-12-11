#!/bin/sh
# no-port-scripts.sh: no shell script of the port, and no program of the host, runs during
# a session.
#   - statically: the release's port-root and port-services have no shell script of their
#     own (port-root files that replace a Xerox script of the same path are Xerox's)
#   - traced: a session started with GVX_TRACE=exec up to the logon sheet; no script the
#     session executed (logs/*.log, "execve(...) -> gvsh 'sh' ... script") is a port-root
#     file of the port's own (Xerox's files, rewritten or not, and the applications in the
#     NS volume are Xerox's); every program executed is the install's (gvsh, the native
#     programs and caches), and of port-services only the port's own native programs
. "$(dirname "$0")/lib.sh"
rel=$(cd "$GVX_HOME/releases/current" && pwd -P)

is_shell() { head -c 64 "$1" 2>/dev/null | head -n 1 | grep -qE '^#! *[^ ]*/(sh|csh|ksh|bash|dash)( |$)'; }
xerox_has() { [ -e "$rel/root$1" ] || [ -e "$rel/variants/sds$1" ]; }

found=$( (cd "$rel" && find port-root port-services -type f ! -path 'port-root/.gvx-native/*') | while read -r f; do
    is_shell "$rel/$f" || continue
    case $f in
    port-root/*) xerox_has "${f#port-root}" || echo "$f" ;;
    *) echo "$f" ;;
    esac
done)
[ -z "$found" ] || { echo "$found" | sed 's/^/  port script: /'; fail "the release has shell scripts of the port"; }
pass "the release has no shell script of the port"

# the logs' sizes before the session: only what is written after them counts
for f in "$GVX_HOME"/logs/*.log; do [ -f "$f" ] && echo "$(wc -c <"$f" | tr -d ' ') $f"; done >"$WORK/trace.sizes"
GVX_TRACE=exec start_session
wait_for 900 "logon sheet" has_window "Logon Option Sheet" || fail "no logon sheet"
stop_session
"$(dirname "$0")/clean.sh" 30 || exit 1
# the executed programs since the session started: the script (the argument after the interpreter and
# its options) for interpreters, else the program
for f in "$GVX_HOME"/logs/*.log; do
    size=$(awk -v f="$f" '{ n = $1; sub(/^[0-9]+ /, "") } $0 == f { print n }' "$WORK/trace.sizes")
    tail -c +$((${size:-0} + 1)) "$f"
done | grep -h 'execve("' |
    sed -n "s/.*execve(\"\([^\"]*\)\") -> \([^ :]*\)\(.*\)/\1 \2 \3/p" >"$WORK/trace.exec"
[ -s "$WORK/trace.exec" ] || fail "no exec in the trace (is GVX_TRACE passed on?)"
home=$(cd "$GVX_HOME" && pwd -P)
bad=$(while read -r guest host args; do
    case $host in
    */opt/XSoft/port/bin/gvsh)
        # the shell (argv[0] sh, ksh, jsh): the script is the first argument after its own
        # options ("sh -c COMMAND" runs no script; COMMAND's programs are traced themselves)
        script=$(printf '%s\n' "$args" | tr -d "'" |
                 awk '$1 !~ /(^|\/)-?(sh|ksh|jsh)$/ { exit }
                      {for (i = 2; i <= NF; i++) { if ($i == "-c") exit; if ($i !~ /^-/) { print $i; exit } }}')
        case $script in
        # a port script: one of port-root that is not a Xerox file there
        /*) if [ -e "$rel/port-root$script" ] && ! xerox_has "$script"; then echo "script $script (from $guest)"; fi ;;
        esac ;;
    "$rel"/port-services/*|"$GVX_HOME"/releases/*/port-services/*)
        case ${host##*/} in
        gvxctl|xnskernel|x8proxy|xist-timestamp) ;;
        *) echo "program $host (from $guest)" ;;
        esac ;;
    "$rel"/*|"$home"/*|"$GVX_HOME"/*) ;;
    *) echo "host program $host (from $guest)" ;;
    esac
done <"$WORK/trace.exec" | sort -u)
n=$(wc -l <"$WORK/trace.exec")
[ -z "$bad" ] || { echo "$bad" | sed 's/^/  ran: /'; fail "a port script or a host program ran during the session"; }
pass "no shell script of the port and no host program ran ($n execs traced)"
