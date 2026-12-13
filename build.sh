#!/bin/sh
# build.sh - build Xerox GlobalView for X (2.1 + 2.3.3) natively for this computer from the
# original CD-ROMs, then install it for the current user.
#
#   git clone ... gvx-port && cd gvx-port && ./build.sh
#
# Linux (x86-64, arm64) and macOS (Apple silicon, Intel; with XQuartz).  No root needed.
#
# The result is a distribution in build/ (the same thing a prebuilt release holds, not
# zipped): build/install.sh, build/release/<id>, build/release.info.  build.sh ends by
# running build/install.sh, which adds the release to the install (see packaging/install.sh).
#
# What it does:
#   1. fetches the GlobalView 2.1 and 2.3.3 CD images from bitsavers (or uses the
#      ISO files / mounted or extracted CDs you name) and extracts them
#   2. re-enacts the Xerox installer (XIST) for GlobalView 2.1 and the 2.3.3 upgrade with
#      every application, with and without Shared Document Services (mock/mockinstall.py)
#   3. translates every SPARC/Solaris program and loadable application module of the install
#      into native code (translator/: gvxtranslate)
#   4. puts the release together in build/release/<id>: the pristine trees, the port's
#      files and native code, the indexes and manifest of the guest's file system
#   5. runs build/install.sh (not with --no-install)
#
# Running it again reuses what is in build/ (the working files are in build/.work): only
# what changed in the sources is rebuilt.
#
# Options:
#   --no-install          only build the distribution in build/
#   --cd21 ISO|DIR        GlobalView 2.1 CD (default: download from bitsavers)
#   --cd233 ISO|DIR       GlobalView 2.3.3 CD
#   --no-modules          do not translate the application modules ahead of time (each is
#                         translated the first time GlobalView loads it)
#   --version V           the version of this build (default: the VERSION file, with
#                         "+dirty" when the git checkout has uncommitted changes)
#   --print-version       print the version this build would have, and stop
#   --jobs N              parallel compile jobs
#   --force               redo every stage
#   --prefix DIR, --license FILE, --no-license, --sds yes|no, --standalone yes|no, --yes
#                         passed on to install.sh (see packaging/install.sh --help)
set -e
REPO=$(cd "$(dirname "$0")" && pwd)
CD21=; CD233=; FORCE=; JOBS=; NOMOD=; NOINSTALL=; PRINTVERSION=; VERSION=; YES=
IARGS=   # install.sh's options (paths with spaces are not supported here)
while [ $# -gt 0 ]; do
    case "$1" in
    --prefix|--license|--sds|--standalone) IARGS="$IARGS $1 $2"; shift ;;
    --no-license) IARGS="$IARGS $1" ;;
    --yes|-y) IARGS="$IARGS --yes"; YES=1 ;;
    --cd21) CD21=$2; shift ;;
    --cd232) shift ;;   # no longer needed (accepted, ignored)
    --cd233) CD233=$2; shift ;;
    --no-modules) NOMOD=1 ;;
    --no-install) NOINSTALL=1 ;;
    --version) VERSION=$2; shift ;;
    --print-version) PRINTVERSION=1 ;;
    --jobs) JOBS=$2; shift ;;
    --force) FORCE=1 ;;
    -h|--help) sed -n '2,/^set -e/p' "$0" | sed 's/^# \{0,1\}//; /^set -e/d'; exit 0 ;;
    *) echo "build.sh: unknown option $1 (see --help)" >&2; exit 2 ;;
    esac
    shift
done

say() { printf '\n\033[1m== %s\033[0m\n' "$*"; }
die() { printf 'build.sh: %s\n' "$*" >&2; exit 1; }
# seconds since the epoch, with a fraction where perl is there to give one
now() { perl -MTime::HiRes=time -e 'printf "%.1f\n", time' 2>/dev/null || date +%s; }
T0=$(now)
OS=$(uname -s); ARCH=$(uname -m)
echo "Starting gvx-port build for $OS $ARCH"

# the working files: the CDs, the Xerox installer's results (pristine), what goes into the
# release (stage) and the compiler's intermediate files
DIST=$REPO/build
PREFIX=$DIST/.work
MEDIA=$PREFIX/media; BUILD=$PREFIX/build
mkdir -p "$MEDIA" "$BUILD"
LICENSE=$BUILD/no-license.dat; : > "$LICENSE"   # (a license is never part of a build)
# what a distribution is made from, relative to the repository
SRC="translator runtime vfs xnskernel x8proxy mock gvxctl gvsh nethub printd overlay packaging docs build.sh README.md"
if [ -z "$VERSION" ]; then
    VERSION=$(cat "$REPO/VERSION")
    # A build of sources that are not what is committed says so.  Dirty: a tracked file
    # changed, or there is an untracked file in a directory that sources are taken from.
    # Not dirty: ignored files (build/, media), untracked files elsewhere, a tree without
    # git, and a tree that is merely inside somebody else's repository.
    if [ "$(cd "$REPO" && git rev-parse --show-toplevel 2>/dev/null)" = "$(cd "$REPO" && pwd -P)" ] &&
       [ -n "$(cd "$REPO" && { git status --porcelain --untracked-files=no
                               git ls-files --others --exclude-standard -- $SRC; } 2>/dev/null)" ]; then
        VERSION=$VERSION+dirty
    fi
fi
VERSION=${VERSION#v}
[ -z "$PRINTVERSION" ] || { echo "$VERSION"; exit 0; }
[ -n "$JOBS" ] || JOBS=$( (nproc || sysctl -n hw.ncpu) 2>/dev/null || echo 2)
stage_done() { [ -z "$FORCE" ] && [ -f "$PREFIX/.done-$1" ]; }
mark() { touch "$PREFIX/.done-$1"; }
# the native-code stage is redone when the translator, runtime or XNS host changed since
# (a git pull followed by ./build.sh rebuilds what changed; unchanged files are reused)
port_stamp() {
    cat "$REPO"/translator/*.[ch] "$REPO"/runtime/*.[chS] "$REPO"/vfs/*.[ch] "$REPO"/xnskernel/*.[ch] 2>/dev/null | cksum | cut -d' ' -f1
}
port_done() { stage_done port && [ "$(cat "$PREFIX/.done-port")" = "$(port_stamp)" ]; }
# the application modules are translated again when the translator changed
mod_stamp() { cat "$REPO"/translator/*.[ch] "$REPO"/runtime/cpu.h | cksum | cut -d' ' -f1; }
mod_done() { stage_done modules && [ "$(cat "$PREFIX/.done-modules")" = "$(mod_stamp)" ]; }
# everything a distribution is made from: when it changed, the distribution is put together again
src_stamp() {
    { echo "$VERSION ${NOMOD:-mod}"; (cd "$REPO" && find $SRC -type f ! -name '*.pyc' ! -name x8proxy -print0 | sort -z | xargs -0 cat); } |
        cksum | cut -d' ' -f1
}
# a compiler cache, if one is installed (GVX_CC_LAUNCHER= turns it off)
if [ -z "${GVX_CC_LAUNCHER+set}" ] && command -v ccache >/dev/null 2>&1; then
    export GVX_CC_LAUNCHER=ccache
fi

# ------------------------------------------------------------------ prerequisites
say "Checking prerequisites"
miss=
for c in python3 curl gunzip xdpyinfo xprop xmodmap xset xrdb xhost; do
    command -v $c >/dev/null 2>&1 || miss="$miss $c"
done
CC=${CC:-$(command -v clang || command -v cc || true)}
[ -n "$CC" ] || miss="$miss clang"
EXTRACT=
if command -v bsdtar >/dev/null 2>&1; then EXTRACT=bsdtar
elif command -v 7z >/dev/null 2>&1; then EXTRACT=7z
else miss="$miss bsdtar"; fi
if [ -n "$miss" ]; then
    echo "missing:$miss"
    if [ "$OS" = Darwin ]; then
        echo "You have to install the Xcode command line tools (xcode-select --install), XQuartz (https://www.xquartz.org) and Python 3"
    else
        echo "You have to install a developer toolchain, curl, Python 3, X11 utilities and fonts"
    fi
    die "install the missing programs and run build.sh again."
fi
export CC
# the translator (gvxtranslate) and the port's other programs (make rebuilds what changed)
make -C "$REPO" -f packaging/Makefile OUT="$BUILD/make" CC="$CC" all >/dev/null || die "make failed"
GVXT="$BUILD/make/bin/gvxtranslate --runtime $REPO"
# the X11 development files (Xlib for the runtime, libXau for x8proxy)
XF="$($GVXT flags x11) $($GVXT flags xau)"
printf '#include <X11/Xlib.h>\n#include <X11/Xauth.h>\nint main(void){return XOpenDisplay(0)==0 && XauFileName()==0;}\n' > "$BUILD/x11test.c"
if ! $CC -o "$BUILD/x11test" "$BUILD/x11test.c" $XF > "$BUILD/x11test.log" 2>&1; then
    cat "$BUILD/x11test.log" >&2
    die "cannot build against X11 (missing Xlib & libXau development files on Linux or XQuartz on macOS)"
fi

# ------------------------------------------------------------------ the CDs
BITSAVERS="https://bitsavers.trailing-edge.com https://bitsavers.org http://www.bitsavers.org"
fetch() {   # name file -> $MEDIA/file
    [ -s "$MEDIA/$2" ] && return
    for m in $BITSAVERS; do
        echo "fetching $1 CD from $m"
        curl -fL --retry 3 -o "$MEDIA/$2.part" "$m/bits/Xerox/XSoft/GVX/$2" && mv "$MEDIA/$2.part" "$MEDIA/$2" && return
    done
    die "could not download $2 (Try downloading it yourself and use --cd argument)"
}
# the CD images are pinned by their sha256 (packaging/media.sha256); an image file with a
# pinned name must match it
sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
verify_media() {
    [ -f "$1" ] || return 0
    want=$(awk -v n="$(basename "$1")" '$2 == n {print $1}' "$REPO/packaging/media.sha256")
    [ -n "$want" ] || return 0
    [ "$(sha256 "$1")" = "$want" ] || die "$1 does not match its checksum!"
}
media() {   # var name bitsavers-file dir -> sets var to the extracted CD directory
    eval "src=\${$1}"
    dir=$MEDIA/$4
    if [ -n "$src" ] && [ -d "$src" ]; then eval "$1=\$(cd \"\$src\" && pwd)"; return; fi
    if [ -f "$dir/.extracted" ] && [ -z "$FORCE" ] && [ -z "$(find "$dir" -name .gvx-case 2>/dev/null | head -n 1)" ]; then eval "$1=\$dir"; return; fi
    if [ -z "$src" ]; then fetch "$2" "$3"; src=$MEDIA/$3; fi
    verify_media "$src"
    iso=$src
    case "$src" in *.gz)
        iso=$MEDIA/$4.iso
        [ -s "$iso" ] || { echo "decompressing $(basename "$src")"; gunzip -c "$src" > "$iso.part" && mv "$iso.part" "$iso"; } ;;
    esac
    echo "extracting $(basename "$iso")"
    rm -rf "$dir"; mkdir -p "$dir"
    # (the 2.3.3 image on bitsavers is truncated: extract what is there)
    if [ $EXTRACT = bsdtar ]; then bsdtar -xf "$iso" -C "$dir" 2>/dev/null || true
    else 7z x -y -o"$dir" "$iso" >/dev/null 2>&1 || true; fi
    chmod -R u+w "$dir"
    # names that differ only in case, and the recording time zone (see the tool)
    python3 "$REPO/mock/isofix.py" "$iso" "$dir" || die "isofix failed on $(basename "$iso")"
    touch "$dir/.extracted"
    eval "$1=\$dir"
}
say "GlobalView CDs"
media CD21 "GlobalView 2.1" 600E68551_GVX_Ver_2.1_SDS_Ver_14.0.iso.gz cd21
media CD233 "GlobalView 2.3.3" GVX_2.3.3_19990422.iso.gz cd233
[ -d "$CD21/installdir.Solaris" ] || die "$CD21 is not the GlobalView 2.1 CD!"
[ -d "$CD233/English/installdir.Solaris" ] || die "$CD233 is not the GlobalView 2.3.3 CD!"

# ------------------------------------------------------------------ pristine
# The Xerox installer (XIST) re-enacted twice: without and with Shared Document Services.
# The tree without SDS is the release's root/; what SDS adds or changes is variants/sds/.
# Reproducible: no install timestamps (the first start makes them), the log and the owners
# an ordinary user cannot give outside the tree, no file newer than SOURCE_DATE_EPOCH (the
# 2.3.3 CD's date).
SDE=924739200
PRISTINE=$PREFIX/pristine
if ! stage_done pristine; then
    say "Creating source distributions"
    mkdir -p "$BUILD/tools"
    $GVXT program "$CD21/installdir.Solaris/XIST/test.o" "$BUILD/tools/test.o" \
        --work "$BUILD/tools/test.o.build" --jobs "$JOBS" || die "translating XIST's test.o failed"
    rm -rf "${PRISTINE:?}"; mkdir -p "$PRISTINE"
    for v in nosds sds; do
        opts=; [ $v = nosds ] && opts=--no-sds
        python3 "$REPO/mock/mockinstall.py" --root "$PRISTINE/$v" --cd21 "$CD21/installdir.Solaris" \
            --cd233 "$CD233/English/installdir.Solaris" --license "$LICENSE" --sparc-tools "$BUILD/tools" \
            --log "$PRISTINE/mockinstall-$v.log" --owners "$PRISTINE/owners-$v" $opts > "$BUILD/mockinstall-$v.out"
        chmod -R u+rwX "$PRISTINE/$v"
        # (a file of that date to compare with and copy from: "@seconds" is GNU's alone)
        TZ=UTC touch -t 199904220000.00 "$BUILD/.sde"
        find "$PRISTINE/$v" -newer "$BUILD/.sde" -exec touch -h -r "$BUILD/.sde" {} +
    done
    mark pristine
    rm -f "$PREFIX/.done-port" "$PREFIX/.done-modules"
fi

# ------------------------------------------------------------------ native code
# Every SPARC program of both trees, translated into its native twin (port-root/.gvx-native);
# the XNS STREAMS host and its drivers; the port's own programs.
STAGE=$PREFIX/stage
if ! port_done; then
    if stage_done port; then say "The translator or runtime changed, rebuilding the native code"
    else say "Translating GVXPackage and GVX binaries"; fi
    mkdir -p "$STAGE/native" "$STAGE/port-services/bin" "$STAGE/port-services/lib" "$STAGE/native-cache/modules"
    for v in nosds sds; do
        $GVXT port --root "$PRISTINE/$v" --native "$STAGE/native" --build "$BUILD/port" | grep -v '^== ' || true
    done
    $GVXT xnskernel --root "$PRISTINE/sds" --out "$STAGE/port-services/bin/xnskernel" \
        --cache "$STAGE/native-cache/modules" --work "$BUILD/xnskernel" || die "building xnskernel failed"
    port_stamp > "$PREFIX/.done-port"
fi
# the port's own programs (make rebuilds what changed)
cp "$BUILD/tools/test.o" "$STAGE/port-services/bin/xist-timestamp"
cp "$BUILD/make/bin/gvxtranslate" "$BUILD/make/bin/gvxctl" "$BUILD/make/bin/gvxidx" "$BUILD/make/bin/gvsh" "$BUILD/make/bin/nethub" \
   "$BUILD/make/bin/gvxprintd" "$STAGE/port-services/bin/"
[ "$STAGE/port-services/bin/x8proxy" -nt "$REPO/x8proxy/x8proxy.c" ] ||
    $CC -O2 -o "$STAGE/port-services/bin/x8proxy" "$REPO/x8proxy/x8proxy.c" $XF
# the Solaris static-library members PCR's symbol search needs (mock/mksunlib.py)
mkdir -p "$STAGE/sunlib"
python3 "$REPO/mock/mksunlib.py" "$STAGE/sunlib" >/dev/null
if [ -z "$NOMOD" ] && ! mod_done; then
    if stage_done modules; then say "The translator changed, translating the code again"
    else say "Translating GVX application modules (this takes a while)"; fi
    $GVXT modules --cache "$STAGE/native-cache/modules" \
        "$PRISTINE/sds/opt/XSoft/GVX/newAppls" "$STAGE/sunlib" | tail -3
    $GVXT ns "$PRISTINE/sds" --cache "$STAGE/native-cache/exec" --jobs "$JOBS" | grep -v '^   ' || true
    mod_stamp > "$PREFIX/.done-modules"
fi

# ------------------------------------------------------------------ the release
# build/release/<id>: root (no SDS), variants/sds, port-root (the port's files over Xerox's,
# and the native twins), port-services, native-cache, the indexes and the manifest.
STAMP=$(src_stamp)
arch=$ARCH; case "$arch" in aarch64) arch=arm64 ;; amd64) arch=x86_64 ;; esac
os=$(echo "$OS" | tr 'A-Z' 'a-z'); [ "$os" = darwin ] && os=macos
ID=$VERSION-$os-$arch
OLDSTAMP=
if [ -f "$DIST/release.info" ]; then
    OLDSTAMP=$(sed -n 's/^RELEASE_STAMP=//p' "$DIST/release.info")
    OLDVERSION=$(sed -n 's/^RELEASE_VERSION=//p' "$DIST/release.info")
    [ "$OLDVERSION" = "$VERSION" ] || OLDSTAMP=
fi
filemode() { stat -c %a "$1" 2>/dev/null || stat -f %Lp "$1"; }
if [ "$STAMP" = "$OLDSTAMP" ] && [ -z "$FORCE" ] && [ -d "$DIST/release/$ID" ] && [ -x "$DIST/install.sh" ]; then
    say "The distribution in $DIST is up to date: release $ID"
else
    say "Putting the distribution together in $DIST: release $ID"
    rm -f "$DIST/release.info"   # (not a distribution while it is being replaced)
    for old in release root gvx-port variants; do rm -rf "${DIST:?}/$old"; done
    REL=$DIST/release/$ID
    mkdir -p "$REL/root" "$REL/variants/sds" "$REL/port-root" "$REL/port-services"
    # root: the tree without SDS (tar keeps the links, modes and times)
    (cd "$PRISTINE/nosds" && tar cf - .) | (cd "$REL/root" && tar xpf -)
    # variants/sds: what SDS adds or changes (it removes nothing; a removal would need a whiteout)
    (cd "$PRISTINE/nosds" && find . ! -type d) | while read -r f; do
        [ -e "$PRISTINE/sds/$f" ] || [ -L "$PRISTINE/sds/$f" ] || die "SDS removes $f: not supported"
    done
    (cd "$PRISTINE/sds" && find . ! -type d) | while read -r f; do
        a=$PRISTINE/nosds/$f; b=$PRISTINE/sds/$f
        if [ -L "$b" ]; then [ -L "$a" ] && [ "$(readlink "$a")" = "$(readlink "$b")" ] && continue
        elif [ -f "$a" ] && ! [ -L "$a" ] && cmp -s "$a" "$b"; then continue; fi
        echo "$f"
    done > "$BUILD/sds.list"
    (cd "$PRISTINE/sds" && tar cf - -T "$BUILD/sds.list") | (cd "$REL/variants/sds" && tar xpf -)
    # (the directories SDS adds, empty ones included, with their modes)
    (cd "$PRISTINE/sds" && find . -type d) | while read -r d; do
        [ -d "$PRISTINE/nosds/$d" ] || { mkdir -p "$REL/variants/sds/$d"; chmod "$(filemode "$PRISTINE/sds/$d")" "$REL/variants/sds/$d"; }
    done
    # port-root: the port's files (overlay/port-root): new files as they are, and the
    # rewritten Xerox files, each a sed script applied to the pristine file whose sha256 it
    # was written for, or a whole new version of it (X with X.orig.sha256, the sha256s of
    # the pristine files it replaces); a changed pristine file fails the build instead of
    # being shadowed
    (cd "$REPO/overlay/port-root" && find . -type f ! -name '*.sed' ! -name '*.orig.sha256') | while read -r f; do
        mkdir -p "$REL/port-root/$(dirname "$f")"; cp -p "$REPO/overlay/port-root/$f" "$REL/port-root/$f"
    done
    (cd "$REPO/overlay/port-root" && find . -name '*.sed') | while read -r f; do
        g=${f%.sed}; src=$PRISTINE/sds/$g
        [ -f "$src" ] || die "overlay $g: no such pristine file"
        [ "$(sha256 "$src")" = "$(cat "$REPO/overlay/port-root/$g.orig.sha256")" ] ||
            die "overlay $g: pristine file changed (checksum does not match $g.orig.sha256)"
        mkdir -p "$REL/port-root/$(dirname "$g")"
        sed -f "$REPO/overlay/port-root/$f" "$src" > "$REL/port-root/$g"; chmod "$(filemode "$src")" "$REL/port-root/$g"
        ! cmp -s "$src" "$REL/port-root/$g" || die "overlay $g: $f changes nothing"
    done
    (cd "$REPO/overlay/port-root" && find . -name '*.orig.sha256') | while read -r f; do
        g=${f%.orig.sha256}
        [ -f "$REPO/overlay/port-root/$g.sed" ] && continue
        [ -f "$REPO/overlay/port-root/$g" ] || die "overlay $g.orig.sha256: no $g"
        n=0
        for v in nosds sds; do
            src=$PRISTINE/$v/$g
            [ -f "$src" ] || continue
            n=$((n + 1))
            grep -qx "$(sha256 "$src")" "$REPO/overlay/port-root/$g.orig.sha256" ||
                die "overlay $g: pristine file ($v) changed (checksum not in $g.orig.sha256)"
            chmod "$(filemode "$src")" "$REL/port-root/$g"
        done
        [ $n -gt 0 ] || die "overlay $g: no such pristine file"
    done
    # the Solaris archives PCR searches (/lib/libc.a, /usr/lib/libm.a ...)
    mkdir -p "$REL/port-root/lib" "$REL/port-root/usr/lib" "$REL/port-root/usr/ccs/lib"
    cp "$STAGE/sunlib/libc.a" "$REL/port-root/lib/libc.a"; cp "$STAGE/sunlib/libc.a" "$REL/port-root/usr/lib/libc.a"
    cp "$STAGE/sunlib/libm.a" "$REL/port-root/usr/lib/libm.a"; cp "$STAGE/sunlib/libm.a" "$REL/port-root/usr/ccs/lib/libm.a"
    # the LaserJet III print manager: GlobalView's option copies it into GVX/bin when the
    # print service first starts (rm, cp -p, chmod 4755); that path is pinned to the
    # program's native build, so the copy changes nothing (the VFS's pinned paths)
    lj3=$($GVXT ns "$PRISTINE/sds" --cache "$STAGE/native-cache/exec" \
        --which 'HP:_Laser:_Jet:_III:_Option') || die "no LaserJet III print manager in newAppls, this should not happen..."
    [ -x "$STAGE/native-cache/exec/$lj3" ] || die "the LaserJet III print manager was not translated, this should not happen..."
    mkdir -p "$REL/port-root/opt/XSoft/GVX/bin"
    cp "$STAGE/native-cache/exec/$lj3" "$REL/port-root/opt/XSoft/GVX/bin/HPLJ3PrintManager"
    PINNED='/opt/XSoft/GVX/bin/HPLJ3PrintManager 0 0 4755 program pinned -'
    # the native twins
    mkdir -p "$REL/port-root/.gvx-native"
    (cd "$STAGE/native" && tar cf - .) | (cd "$REL/port-root/.gvx-native" && tar xpf -)
    # port-services: gvxctl, xnskernel, x8proxy, gvxprintd (the virtual printer and lp), and
    # the translator with the runtime for what is translated at run time
    (cd "$STAGE" && tar cf - port-services native-cache) | (cd "$REL" && tar xpf -)
    PS=$REL/port-services
    # the run-time fallback: gvxtranslate (in bin/), the runtime's headers and its objects
    # (compiled once by the port stage), linked with what it translates
    mkdir -p "$PS/runtime" "$PS/vfs" "$PS/rtobj"
    cp "$REPO"/runtime/*.h "$PS/runtime/"; cp "$REPO"/vfs/*.h "$PS/vfs/"
    cp "$BUILD"/port/.rtobj/*.o "$PS/rtobj/"
    # gvsh, and the commands it answers under their guest names (symbolic links): /usr/bin
    # (and /bin, which is a link to it, as on Solaris), the system commands of /usr/sbin,
    # the BSD ones of /usr/ucb, /sbin/sh
    PRB=$REL/port-root
    mkdir -p "$PRB/opt/XSoft/port/bin" "$PRB/usr/bin" "$PRB/usr/sbin" "$PRB/usr/ucb" "$PRB/sbin"
    mv "$PS/bin/gvsh" "$PRB/opt/XSoft/port/bin/gvsh"
    for c in $("$PRB/opt/XSoft/port/bin/gvsh" --list); do
        case $c in \[) continue ;; esac
        [ -e "$PRB/usr/bin/$c" ] || ln -s "../../opt/XSoft/port/bin/gvsh" "$PRB/usr/bin/$c"
    done
    for c in swap psrinfo autopush ifconfig mount umount ipcs; do
        ln -sf "../../opt/XSoft/port/bin/gvsh" "$PRB/usr/sbin/$c"
    done
    for c in echo whoami ps; do ln -sf "../../opt/XSoft/port/bin/gvsh" "$PRB/usr/ucb/$c"; done
    ln -sf "../opt/XSoft/port/bin/gvsh" "$PRB/sbin/sh"
    ln -sfn usr/bin "$PRB/bin"
    ln -sf "../bin/gvsh" "$PRB/opt/XSoft/port/bin/ipcs"
    # what the guest sees (owners, modes with the setuid bits, classes, the twins) is in the
    # attributes and the indexes; the files on disk belong to whoever installs them
    for v in nosds sds; do
        layers="root=$REL/root"
        [ $v = sds ] && layers="$layers variants/sds=$REL/variants/sds"
        owners=; [ -s "$PRISTINE/owners-$v" ] && owners="--owners $PRISTINE/owners-$v"
        "$PS/bin/gvxidx" attrs "$BUILD/attrs-$v" --native "$REL/port-root/.gvx-native" $owners $layers "port-root=$REL/port-root"
        echo "$PINNED" | while read -r p rest; do
            grep -q "^$p " "$BUILD/attrs-$v" || die "pinned $p is in no layer"
            sed "s|^$p .*|$p $rest|" "$BUILD/attrs-$v" > "$BUILD/attrs-$v.tmp" && mv "$BUILD/attrs-$v.tmp" "$BUILD/attrs-$v"
        done
        "$PS/bin/gvxidx" build "$REL/vfs-$v.idx" --attrs "$BUILD/attrs-$v" $layers "port-root=$REL/port-root"
    done
    chmod -R u+rwX,go+rX,go-w "$REL"
    find "$REL" -type f \( -perm -4000 -o -perm -2000 \) -exec chmod ug-s {} +
    head=$(printf '  "release": "%s",\n  "version": "%s",\n  "platform": "%s-%s",\n  "gvx": "2.3.3",\n  "source_date_epoch": %s,\n' \
        "$ID" "$VERSION" "$os" "$arch" "$SDE")
    "$PS/bin/gvxidx" manifest "$REL/vfs-sds.idx" "$REL/manifest.json" "$head
"
    cp "$REPO/packaging/install.sh" "$DIST/install.sh"; chmod 755 "$DIST/install.sh"
    cp "$REPO/README.md" "$DIST/README.md"
    printf 'RELEASE_ID=%s\nRELEASE_OS=%s\nRELEASE_ARCH=%s\nRELEASE_VERSION=%s\nRELEASE_STAMP=%s\n' \
        "$ID" "$OS" "$arch" "$VERSION" "$STAMP" > "$DIST/release.info"
    cp "$DIST/release.info" "$REL/release.info"
    # the sha256 of every file of the release, which "gvxctl release add" checks
    "$PS/bin/gvxidx" sums "$REL" "$REL/release.sha256"
    touch -r "$REL/release.info" "$REL/release.sha256"   # (nothing of a release is newer than release.info)
fi

# ------------------------------------------------------------------ install
say "Build complete (took $(echo "$(now) $T0" | awk '{printf "%.1f", $1 - $2}') seconds)"
if [ -n "$NOINSTALL" ]; then
    echo "Not installed (--no-install).  To install: $DIST/install.sh"
    exit 0
fi
exec "$DIST/install.sh" $IARGS
