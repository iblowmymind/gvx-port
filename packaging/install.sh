#!/bin/sh
# install.sh - install GlobalView for X (gvx-port) for the current user from the package or
# distribution directory this script is part of (release/<id> next to it).  All the work is
# done by the release's own gvxctl ("gvxctl release add"): it copies and verifies the
# release, and on a first install makes the install directory (default ~/GlobalView) with
# its settings; on an existing install the new release also becomes the current one
# ("gvxctl release use"), which a running session prevents.  No compiler and no root needed.
#
# Options (anything not given is asked on a first install; --yes takes the defaults):
#   --prefix DIR          install location (default ~/GlobalView)
#   --license FILE        your GlobalView license file (license.dat)
#   --no-license          install without one (later: gvxctl license FILE)
#   --sds yes|no          Shared Document Services (Clearinghouse, mail, print and file
#                         services for the XNS network)                          [default no]
#   --standalone yes|no   standalone workstation: no XNS network                [default no]
#   --path yes|no         add the install's bin/ to PATH in your shell profile
#   --force               install the release again if it is there already
#   --yes                 do not ask; use the defaults for anything not given
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
case " $* " in *" -h "*|*" --help "*) sed -n '2,/^set -e/p' "$0" | sed 's/^# \{0,1\}//; /^set -e/d'; exit 0 ;; esac
for r in "$HERE"/release/*/manifest.json; do
    [ -f "$r" ] || { echo "install.sh: no release in $HERE/release (extract the whole package)" >&2; exit 1; }
    REL=$(dirname "$r")
done
[ "$(id -u)" != 0 ] || { echo "install.sh: install GlobalView as the user who runs it, not as root" >&2; exit 1; }
"$REL/port-services/bin/gvxctl" release add "$HERE" "$@"
# an existing install: the release just added becomes the current one
PREFIX=${GVX_HOME:-$HOME/GlobalView}
while [ $# -gt 0 ]; do [ "$1" = --prefix ] && PREFIX=$2; shift; done
cur=$(readlink "$PREFIX/releases/current" 2>/dev/null || true)
id=$(basename "$REL")
[ "$cur" = "$id" ] || GVX_HOME=$PREFIX "$PREFIX/bin/gvxctl" release use "$id"
