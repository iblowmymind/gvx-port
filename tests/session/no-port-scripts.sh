#!/bin/sh
# no-port-scripts.sh: no shell script of the port runs during a session.
#   - statically: the release's port-root and port-services have no shell script of their
#     own (port-root files that replace a Xerox script of the same path are Xerox's)
#   - traced: a session started with GVX_TRACE=exec up to the logon sheet; no script the
#     runtime and the shell bridge executed (logs/*.log, "execve(...) -> interpreter ...
#     script") is a port-root file of the port's own (Xerox's files, rewritten or not, and
#     the applications in the NS volume are Xerox's), and no program under port-services
#     but the port's own native programs ran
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

mark=$WORK/trace.mark
: >"$mark"
GVX_TRACE=exec start_session
wait_for 900 "logon sheet" has_window "Logon Option Sheet" || fail "no logon sheet"
stop_session
"$(dirname "$0")/clean.sh" 30 || exit 1
# the executed programs since the mark: the script (the argument after the interpreter and
# its options) for interpreters, else the program
find "$GVX_HOME/logs" -name '*.log' -newer "$mark" -exec grep -h 'execve("' {} + |
    sed -n "s/.*execve(\"\([^\"]*\)\") -> \([^ :]*\)\(.*\)/\1 \2 \3/p" >"$WORK/trace.exec"
[ -s "$WORK/trace.exec" ] || fail "no exec in the trace (is GVX_TRACE passed on?)"
bad=$(while read -r guest host args; do
    case $host in
    */sh|*/csh|*/ksh|*/bash|*/dash|*/tcsh)
        # the script: the first argument after the interpreter's own options ("sh -c
        # COMMAND" runs no script; COMMAND's programs are traced themselves)
        script=$(printf '%s\n' "$args" | tr -d "'" |
                 awk '{for (i = 2; i <= NF; i++) { if ($i == "-c") exit; if ($i !~ /^-/) { print $i; exit } }}')
        case $script in
        # a port script: one of port-root that is not a Xerox file there, or anything of
        # the install outside the release's Xerox trees and the data volumes
        /*) if [ -e "$rel/port-root$script" ] && ! xerox_has "$script"; then echo "script $script (from $guest)"; fi ;;
        esac ;;
    "$rel"/port-services/*)
        case ${host##*/} in
        gvxctl|gvxapplets|xnskernel|x8proxy|xist-timestamp) ;;
        *) echo "program $host (from $guest)" ;;
        esac ;;
    esac
done <"$WORK/trace.exec" | sort -u)
n=$(wc -l <"$WORK/trace.exec")
[ -z "$bad" ] || { echo "$bad" | sed 's/^/  ran: /'; fail "a port script ran during the session"; }
pass "no shell script of the port ran ($n execs traced)"
