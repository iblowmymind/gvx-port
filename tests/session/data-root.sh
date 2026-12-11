#!/bin/sh
# data-root.sh: the confinement test of data/root, the session's changes to the release's
# own directories.  Allowed: the whiteouts of the applications loaded from newAppls, the
# workstation's settings in bwsdata, the host id and the install time stamps.  Anything
# else fails the test.  The installed release itself must be unchanged.
. "$(dirname "$0")/lib.sh"
d=$GVX_HOME/data/root
[ -d "$d" ] || fail "no $d"
uid=$(id -u)
bad=$(cd "$d" && find . ! -type d | sed 's|^\./||' | while IFS= read -r f; do
    case $f in
        opt/XSoft/GVX/newAppls/.wh.*) ;;
        opt/XSoft/GVX/system/bwsdata/Software.options) ;;
        opt/XSoft/GVX/system/bwsdata/ProductFactoring.cache) ;;
        opt/XSoft/GVX/system/bwsdata/WorkstationProfile) ;;
        opt/XSoft/GVX/system/bwsdata/DefaultUserPalettes) ;;
        opt/XSoft/GVX/system/bwsdata/DefaultUserProfile) ;;
        opt/XSoft/Comm/hostid.*) ;;
        opt/XSoft/GVX/system/timestamp.tmp|opt/XSoft/GVX/system/.FSstamp) ;;
        *) echo "$f" ;;
    esac
done)
wh=$(find "$d/opt/XSoft/GVX/newAppls" -name '.wh.*' 2>/dev/null | wc -l)
if [ -n "$bad" ]; then
    say "FAIL: unexpected files in data/root:"
    echo "$bad" | head -n 40
    exit 1
fi
pass "data/root holds only the expected files ($wh newAppls whiteouts)"

# the installed release is read-only for sessions: nothing is written into it (and there is
# no Python byte code: the release has no Python)
rel=$(cd "$GVX_HOME/releases/current" 2>/dev/null && pwd -P)
[ -n "$rel" ] || fail "no releases/current"
w=$(find "$rel" \( -name __pycache__ -o \( -newer "$rel/release.info" ! -type d \) \) -print 2>/dev/null | head -n 20)
[ -z "$w" ] || { say "FAIL: written into the release:"; echo "$w"; exit 1; }
pass "nothing written into the release"
