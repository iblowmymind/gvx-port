#!/bin/sh
# compare.sh BEFORE AFTER: the immutability test (the release is as installed) and the
# confinement test (nothing of the session outside the install) between two snapshots
. "$(dirname "$0")/lib.sh"
a=${1:?usage: compare.sh BEFORE AFTER}
b=${2:?usage: compare.sh BEFORE AFTER}
st=0
for k in release host ipc; do
    [ -f "$WORK/$a.$k" ] && [ -f "$WORK/$b.$k" ] || fail "no snapshot $a.$k or $b.$k"
    # the Word-for-Word link keeps its directory in the home directory (as on Solaris)
    if diff "$WORK/$a.$k" "$WORK/$b.$k" | grep '^[<>]' |
        grep -v "^> [a-z ]* [0-9]* $HOME/gv@[^/]*\(/.*\)\?\$" >"$WORK/$a-$b.$k.diff"; then
        say "FAIL: $k differs ($WORK/$a-$b.$k.diff):"
        head -n 20 "$WORK/$a-$b.$k.diff"
        st=1
    else
        case $k in
            release) pass "immutability: the release is unchanged" ;;
            host) pass "confinement: no files outside the install" ;;
            ipc) pass "confinement: no System V IPC objects left" ;;
        esac
    fi
done
exit $st
