#!/bin/sh
# install.sh - install Xerox GlobalView for X (gvx-port) for the current user from a
# distribution: a prebuilt release, or the build/ directory that build.sh makes.  The
# distribution holds one release (release/<id>: GlobalView 2.1 + 2.3.3 as the Xerox
# installer leaves it, with and without Shared Document Services, the port's own files and
# the native code of every program); install.sh adds it to the install directory and makes
# it the current release:
#
#   ~/GlobalView/releases/<id>/      the release (never written to by GlobalView)
#   ~/GlobalView/releases/current    -> <id>
#   ~/GlobalView/config/gvx-port.toml  the settings (written once, with the answers below)
#   ~/GlobalView/data/               everything GlobalView keeps (the license, desktops,
#                                    the NS volume, SDS data, what it changes)
#   ~/GlobalView/run/, logs/         the running session's files, the logs
#   ~/GlobalView/bin/gvxctl, startgvx
#
# No compiler and no root needed; nothing outside the install directory is changed apart
# from the startgvx and gvxctl commands (and, if you agree, a PATH line in your profile).
# Installing a release that is already there again needs --force; data/ and config/ are
# never touched by it.  An install of the earlier layout (a root/ directory) is refused:
# move it away first.
#
# Options (anything not given is asked for on a first install; --yes takes the defaults):
#   --prefix DIR          install location (default ~/GlobalView)
#   --bin DIR             where the startgvx and gvxctl commands go (default ~/.local/bin)
#   --license FILE        your GlobalView license file (license.dat)
#   --no-license          install without one (add it later: ./install.sh --license FILE)
#   --sds yes|no          Shared Document Services (Clearinghouse, mail, print and file
#                         services for the XNS network)                          [default no]
#   --standalone yes|no   standalone workstation: no XNS network                [default no]
#   --force               install the release again if it is there already
#   --yes                 do not ask; use the defaults for anything not given
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
PREFIX=; BIN=; LICENSE=; SDS=; STANDALONE=; YES=; NOLIC=; FORCE=
while [ $# -gt 0 ]; do
    case "$1" in
    --prefix) PREFIX=$2; shift ;;
    --bin) BIN=$2; shift ;;
    --license) LICENSE=$2; shift ;;
    --no-license) NOLIC=1 ;;
    --sds) SDS=$2; shift ;;
    --standalone) STANDALONE=$2; shift ;;
    --force) FORCE=1 ;;
    --yes|-y) YES=1 ;;
    -h|--help) sed -n '2,/^set -e/p' "$0" | sed 's/^# \{0,1\}//; /^set -e/d'; exit 0 ;;
    *) echo "install.sh: unknown option $1 (see --help)" >&2; exit 2 ;;
    esac
    shift
done

say() { printf '\n\033[1m== %s\033[0m\n' "$*"; }
die() { printf 'install.sh: %s\n' "$*" >&2; exit 1; }
ask() {
    eval "cur=\${$1}"
    [ -n "$cur" ] && return
    if [ -n "$YES" ] || ! [ -t 0 ]; then eval "$1=\$3"; return; fi
    if [ -n "$3" ]; then printf '%s [%s]: ' "$2" "$3"; else printf '%s: ' "$2"; fi
    read ans </dev/tty || ans=
    eval "$1=\${ans:-\$3}"
}
yesno() { case "$1" in [Yy]*|1|true|on) echo yes ;; *) echo no ;; esac; }
info() { [ -f "$1" ] && sed -n "s/^$2=//p" "$1" | head -1; }

OS=$(uname -s); ARCH=$(uname -m)
ID=$(info "$HERE/release.info" RELEASE_ID)
[ -n "$ID" ] && [ -d "$HERE/release/$ID" ] ||
    die "this script installs the distribution it is part of, and there is none in $HERE.
Extract a release and run its install.sh, or build one from source with ./build.sh"
RELEASE_OS=$(info "$HERE/release.info" RELEASE_OS); RELEASE_ARCH=$(info "$HERE/release.info" RELEASE_ARCH)
echo "GlobalView for X, release $ID"
case "$ARCH" in aarch64) A=arm64 ;; amd64) A=x86_64 ;; *) A=$ARCH ;; esac
[ "$OS" = "$RELEASE_OS" ] && [ "$A" = "$RELEASE_ARCH" ] ||
    die "this distribution is for $RELEASE_OS $RELEASE_ARCH, not $OS $ARCH (build from source with build.sh)"

ask PREFIX "Install GlobalView in" "$HOME/GlobalView"
mkdir -p "$PREFIX"; PREFIX=$(cd "$PREFIX" && pwd)
[ "$HERE" != "$PREFIX" ] || die "the install location is the distribution itself; choose another directory"
[ ! -d "$PREFIX/root/opt/XSoft" ] ||
    die "$PREFIX holds an install of the earlier layout (root/); move it away first (its data is not taken over)"
FIRST=; [ -f "$PREFIX/config/gvx-port.toml" ] || FIRST=1
if [ -n "$LICENSE" ]; then
    [ -f "$LICENSE" ] || die "no license file $LICENSE"
    LICENSE=$(cd "$(dirname "$LICENSE")" && pwd)/$(basename "$LICENSE")
fi
if [ -n "$FIRST" ]; then
    ask SDS "Shared Document Services (Clearinghouse, mail, print, file services)? (yes/no)" no
    ask STANDALONE "Standalone workstation without an XNS network? (yes/no)" no
    SDS=$(yesno "$SDS"); STANDALONE=$(yesno "$STANDALONE")
    [ -n "$NOLIC" ] || ask LICENSE "GlobalView license file (license.dat) (leave blank for the 6-day grace period)" ""
    if [ -n "$LICENSE" ]; then
        [ -f "$LICENSE" ] || die "no license file $LICENSE"
        LICENSE=$(cd "$(dirname "$LICENSE")" && pwd)/$(basename "$LICENSE")
    fi
fi
ask BIN "Put the startgvx and gvxctl commands in" "$HOME/.local/bin"
mkdir -p "$BIN"; BIN=$(cd "$BIN" && pwd)

# ------------------------------------------------------------------ prerequisites
say "Checking prerequisites"
miss=
for c in python3 csh xdpyinfo xprop xmodmap xset xrdb xhost; do
    command -v $c >/dev/null 2>&1 || miss="$miss $c"
done
if [ -n "$miss" ]; then
    echo "missing:$miss"
    if [ "$OS" = Darwin ]; then
        echo "Install XQuartz (https://www.xquartz.org) and Python 3 (xcode-select --install)."
    else
        echo "Debian/Ubuntu: sudo apt install python3 csh x11-utils x11-xserver-utils xfonts-75dpi xfonts-100dpi"
        echo "Fedora:        sudo dnf install python3 tcsh xorg-x11-utils xorg-x11-server-utils xorg-x11-fonts-75dpi xorg-x11-fonts-100dpi"
    fi
    die "install the missing programs and run install.sh again"
fi

# ------------------------------------------------------------------ the release
R=$PREFIX/releases
mkdir -p "$R"
if [ -d "$R/$ID" ] && [ -z "$FORCE" ] && cmp -s "$HERE/release/$ID/release.info" "$R/$ID/release.info"; then
    echo "release $ID is installed already (--force installs it again)"
else
    if [ -d "$R/$ID" ] && [ "$(readlink "$R/current" 2>/dev/null)" = "$ID" ] &&
       "$R/$ID/port-services/bin/gvxctl" status >/dev/null 2>&1; then
        die "a session of release $ID is running; stop it first (gvxctl stop)"
    fi
    say "Installing release $ID in $PREFIX"
    rm -rf "$R/$ID.partial"
    mkdir "$R/$ID.partial"
    # tar keeps the links and modes (cp -a is not the same everywhere)
    (cd "$HERE/release/$ID" && tar cf - .) | (cd "$R/$ID.partial" && tar xpf -)
    rm -rf "$R/$ID.old"
    [ -d "$R/$ID" ] && mv "$R/$ID" "$R/$ID.old"
    mv "$R/$ID.partial" "$R/$ID"
    rm -rf "$R/$ID.old"
fi
# switch "current" in one step where mv can replace a link to a directory (-T); a plain
# "mv -f" would move the new link into the old release instead
ln -sfn "$ID" "$R/current.new"
mv -Tf "$R/current.new" "$R/current" 2>/dev/null ||
    { rm -f "$R/current.new"; ln -sfn "$ID" "$R/current"; }
mkdir -p "$PREFIX/config" "$PREFIX/data" "$PREFIX/run" "$PREFIX/logs" "$PREFIX/bin"
GVXCTL=$R/current/port-services/bin/gvxctl
if [ -n "$FIRST" ]; then
    sds="false"; [ "$SDS" = yes ] && sds="true "
    sa="false"; [ "$STANDALONE" = yes ] && sa="true "
    "$GVXCTL" config default | sed -e "s/^sds = false/sds = $sds/" -e "s/^standalone = false/standalone = $sa/" \
        > "$PREFIX/config/gvx-port.toml"
    echo "settings: $PREFIX/config/gvx-port.toml"
fi
ln -sfn ../releases/current/port-services/bin/gvxctl "$PREFIX/bin/gvxctl"
ln -sfn gvxctl "$PREFIX/bin/startgvx"

# ------------------------------------------------------------------ license, commands
if [ -n "$LICENSE" ] && [ -s "$LICENSE" ]; then
    cp "$LICENSE" "$PREFIX/data/license.dat" && chmod 644 "$PREFIX/data/license.dat"
    echo "license installed: $PREFIX/data/license.dat"
elif [ -s "$PREFIX/data/license.dat" ]; then
    echo "license: $PREFIX/data/license.dat"
else
    echo "no license installed: GlobalView uses the 6-day grace period; install one later with ./install.sh --license FILE"
fi
ln -sfn "$PREFIX/bin/gvxctl" "$BIN/gvxctl"
ln -sfn "$PREFIX/bin/startgvx" "$BIN/startgvx"
say "Done"
case ":$PATH:" in
*":$BIN:"*) echo "Start it with: startgvx" ;;
*)  rc=$HOME/.profile; [ "$OS" = Darwin ] && rc=$HOME/.zprofile
    line="export PATH=\"$BIN:\$PATH\""
    a=yes; [ -t 0 ] && [ -z "$YES" ] && { printf 'Add %s to PATH in %s? [yes]: ' "$BIN" "$rc"; read a </dev/tty || a=; a=${a:-yes}; }
    if [ "$(yesno "$a")" = yes ]; then
        grep -qF "$line" "$rc" 2>/dev/null || echo "$line" >> "$rc"
        echo "Added $BIN to PATH in $rc (open a new terminal), then start it with: startgvx"
    else
        echo "Start it with: $BIN/startgvx"
    fi ;;
esac
