#!/bin/sh
# regenerate.sh TOYBOX_TREE
# Regenerates gvsh/toybox-gen/generated from gvsh/toybox-gen/mini.config, with the build
# scripts of a full toybox release tree (the tarball named in gvsh/vendor/toybox/VENDOR,
# unpacked; it is built there, so pass a scratch copy).  Run when mini.config or the
# vendored toybox changes, and add a command's source to gvsh/vendor/toybox as well.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tree=$1
[ -f "$tree/scripts/make.sh" ] || { echo "regenerate.sh: $tree is not a toybox source tree" >&2; exit 1; }
cd "$tree"
make allnoconfig KCONFIG_ALLCONFIG="$here/mini.config" >/dev/null
make >/dev/null
for f in config.h flags.h globals.h help.h newtoys.h tags.h; do
    cp "generated/$f" "$here/generated/$f"
done
echo "regenerate.sh: $here/generated updated"
