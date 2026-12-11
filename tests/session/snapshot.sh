#!/bin/sh
# snapshot.sh NAME: what the immutability and confinement tests compare, saved as
# $WORK/NAME.{release,host,ipc}
#   release  every file of the installed release with its type, mode, size and checksum
#   host     the host places a session must not touch: /tmp, /var/tmp, /dev/shm and the
#            home directory outside the install (names, types, sizes of this user's files)
#   ipc      this user's System V shared memory segments and semaphores
. "$(dirname "$0")/lib.sh"
name=${1:?usage: snapshot.sh NAME}

rel=$(cd "$GVX_HOME/releases/current" && pwd -P) || fail "no installed release"
(cd "$rel" && find . -print | LC_ALL=C sort | while IFS= read -r f; do
    if [ -f "$f" ] && [ ! -L "$f" ]; then
        printf '%s %s\n' "$(stat -c '%F %a %s' "$f" 2>/dev/null || stat -f '%HT %Lp %z' "$f")" \
            "$(cksum <"$f" | cut -d' ' -f1) $f"
    else
        printf '%s %s\n' "$(stat -c '%F %a' "$f" 2>/dev/null || stat -f '%HT %Lp' "$f")" "$f"
    fi
done) >"$WORK/$name.release"

uid=$(id -u)
home=$(cd "$HOME" && pwd -P)
gvx=$(cd "$GVX_HOME" && pwd -P)
work=$(cd "$WORK" && pwd -P)
tests=$(cd "$(dirname "$0")" && pwd -P)
{
    for d in /tmp /var/tmp /dev/shm; do
        [ -d "$d" ] && find "$d" -xdev -user "$uid" ! -path "$work" ! -path "$work/*" \
            ! -path "$gvx" ! -path "$gvx/*" -print 2>/dev/null
    done
    find "$home" -xdev ! -path "$gvx" ! -path "$gvx/*" ! -path "$work" ! -path "$work/*" \
        ! -path "$tests" ! -path "$tests/*" -print 2>/dev/null
} | LC_ALL=C sort | while IFS= read -r f; do
    # contents of the user's own shell and editor history are not the session's
    case $f in
        "$home"/.*history|"$home"/.lesshst|"$home"/.cache|"$home"/.cache/*) continue ;;
    esac
    printf '%s %s\n' "$(stat -c '%F %s' "$f" 2>/dev/null || stat -f '%HT %z' "$f")" "$f"
done >"$WORK/$name.host"

ipcs -m 2>/dev/null | awk -v u="$(id -un)" '$3 == u { print "shm", $1, $2, $5 }' |
    LC_ALL=C sort >"$WORK/$name.ipc"
ipcs -s 2>/dev/null | awk -v u="$(id -un)" '$3 == u { print "sem", $1, $2 }' |
    LC_ALL=C sort >>"$WORK/$name.ipc"
say "snapshot $name: $(wc -l <"$WORK/$name.release") release entries," \
    "$(wc -l <"$WORK/$name.host") host entries, $(wc -l <"$WORK/$name.ipc") IPC objects"
