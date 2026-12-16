#!/bin/sh
# check-env.sh - every GVX_ environment variable the sources use is one of the documented
# ones: it is in one of the lists below, and each of them is named in docs/NOTES.md
# ("Environment variables").  Run by the unit tests (packaging/Makefile, target test) from the repository.
#
# The groups:
#   user        set by the user: the install to use, and debugging that overrides the file
#   internal    set by gvxctl (or the runtime) for the programs of a session; never by hand
#   developer   switches of the runtime's source, for debugging the port itself
#   build       the build and its tools (compiler cache and flags, the mock install's choices)
#   test        the session tests
#   until       kept until the feature they belong to goes (the phase that removes it); none now
user="GVX_HOME GVX_TRACE GVX_CACHE_STRICT"
internal="GVX_SESSION GVX_CWD GVX_VCRED GVX_FAKEROOT GVX_LOG GVX_XNSK_SOCKET GVX_VPS GVX_HOST_DISPLAY
          GVX_PRINTER_DEV GVX_PRINT_DROP GVX_PRINT_ACTION GVX_PRINTER GVX_PAPER GVX_SHM_EXT_ON"
developer="GVX_BREAK GVX_BREAK_PEEK GVX_BREAK_STR GVX_WATCH GVX_PRECALL GVX_PRECALL_EXIT GVX_HEAPWATCH
           GVX_SHM_ARENA GVX_TEST_PAGESIZE GVX_DIR_SNAPSHOT GVX_WAKE_PIPE"
build="GVX_CC_LAUNCHER GVX_RUNTIME GVX_CFLAGS GVX_RTOBJ GVX_STANDALONE GVX_XNS_DOMAIN GVX_XNS_ORG GVX_PRINTER_MODEL"
test="GVX_TEST_PASSWORD GVX_TEST_UPGRADE_APP GVX_TEST_CH_USER GVX_TEST_CH_PASSWORD GVX_TEST_USER GVX_TEST_DOMAIN GVX_TEST_ORG GVX_TEST_WORK GVX_ORG_PASSWORD GVX_HOME2"
until=""

cd "$(dirname "$0")/.." || exit 2
known=" $(echo $user $internal $developer $build $test $until) "
# a GVX_ name in a string or a shell expansion (macros and header guards are not quoted)
used=$(find gvxctl runtime vfs xnskernel x8proxy gvsh printd nethub mock translator tests overlay packaging .github build.sh \
           -type f \( -name '*.c' -o -name '*.h' -o -name '*.py' -o -name '*.sh' -o -name Makefile -o -name '*.sed' -o -name '*.yml' \
           -o ! -name '*.*' \) ! -name check-env.sh 2>/dev/null |
       xargs grep -ohE "[\"'\$]\{?GVX_[A-Z0-9_]+([^A-Za-z0-9_]|\$)" |
       sed -E 's/^[^G]*//; s/[^A-Z0-9_]$//' | sort -u)
bad=0
for v in $used; do
    case "$known" in
    *" $v "*) ;;
    *) echo "check-env: $v is not a documented environment variable (tests/check-env.sh)"; bad=1 ;;
    esac
done
for v in $known; do
    grep -q "\b$v\b" docs/NOTES.md || { echo "check-env: $v is not named in docs/NOTES.md"; bad=1; }
done
[ $bad = 0 ] && echo "check-env: $(echo $used | wc -w) GVX_ variables used, all $(echo $known | wc -w) known ones documented"
exit $bad
