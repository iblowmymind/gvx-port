#!/bin/sh
# check-repo.sh [RELEASE_DIR...] - the repository checks (run by packaging/Makefile's test target from the
# repository; tests/check-env.sh is the third):
#   1. no Python and no shell script file (*.py, *.pyc, *.sh) in what a release is made of:
#      the port's files of port-root (overlay/port-root) and, when one is given or build.sh
#      has made one (build/release/<id>), the release itself
#   2. no string "/tmp/ in the sources of the programs that run on the host: the session's
#      files are in the install's run/ directory; the guest's /tmp and the host's X socket
#      directory are named once, in the VFS mount table (vfs/layout.h, vfs/layout.c)
cd "$(dirname "$0")/.." || exit 2
bad=0

# ------------------------------------------------------------------ 1
[ $# -gt 0 ] || set -- $(ls -d build/release/*/ 2>/dev/null)
bad1=0
for d in overlay/port-root "$@"; do
    [ -d "$d" ] || { echo "check-repo: $d: no such directory"; bad=1; continue; }
    found=$(find "$d" -type f \( -name '*.py' -o -name '*.pyc' -o -name '*.sh' \) | head -20)
    if [ -n "$found" ]; then
        echo "$found" | sed 's/^/check-repo: a script file in a release: /'
        bad=1 bad1=1
    fi
done
[ $bad1 = 1 ] || echo "check-repo: no .py or .sh in overlay/port-root${1:+ and $*}"

# ------------------------------------------------------------------ 2
srcs=$(find gvxctl vfs runtime xnskernel x8proxy nethub printd translator -type f \( -name '*.c' -o -name '*.h' -o -name '*.S' \) \
           ! -path vfs/layout.c ! -path vfs/layout.h 2>/dev/null)
srcs="$srcs $(ls gvsh/*.c gvsh/*.h 2>/dev/null) packaging/install.sh build.sh packaging/Makefile"
hits=$(grep -nE "[\"']/tmp/" $srcs)
if [ -n "$hits" ]; then
    echo "$hits" | sed 's/^/check-repo: a host path in \/tmp: /'
    bad=1
fi
[ -n "$hits" ] || echo "check-repo: no \"/tmp/ in the host programs' sources (outside the VFS mount table)"
exit $bad
