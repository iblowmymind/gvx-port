#!/bin/sh
# upgrade.sh: the upgrade flip.  From the current release A of an install that has booted
# with Shared Document Services (fixval has stamped), a release B is made in $WORK that
# differs from A in
#   - one rewritten Xerox script: port-root's XWSScript (GlobalView proper's start script)
#     also writes "upgrade-test-B" to $XWS_TOPDIR/misc/upgrade-test
#   - one SDS program: px2.v2 is the copy fixval stamped under A (a valid program that
#     differs from A's)
#   - one program file the user changes under A: msfilters/w4w611t gets a comment line
#   - one newAppls application ($GVX_TEST_UPGRADE_APP): a new version of it (bytes added)
# and re-indexed the way build.sh indexes a release (gvxidx attrs-of, build, manifest, sums).
# Then, with files the user changed under A (a data file, a program file, a new file):
#   1. B is added; with a session of A running, release use, backup create and restore are
#      refused
#   2. release use B, boot: B's script and programs in effect (the stale-shadow rule hides
#      the copies made under A: fixval's px2.v2, the user's w4w611t), fixval ran again and
#      accepted B's px2.v2 (fixval.stamp names B), the new version of the
#      application was installed, the user's data file and new file are kept
#   3. release use A, boot: A's files in effect again, the user's change of the program file
#      is back (its copy was made under A), fixval ran again for A
#   4. release remove B; the current release cannot be removed; doctor finds no problem
# Needs: an install with sds = true that has booted, $DISPLAY with a window manager, xdotool.
. "$(dirname "$0")/lib.sh"
need xdotool
APP=${GVX_TEST_UPGRADE_APP:-Danish:_Hyphenation}
cfg=$GVX_HOME/config/gvx-port.toml
grep -q '^sds = true' "$cfg" || fail "the upgrade test needs an install with sds = true"
session_running && fail "a session is running"
A=$(basename "$(cd "$GVX_HOME/releases/current" && pwd -P)")
RA=$GVX_HOME/releases/$A
stamp=$GVX_HOME/data/port-services/fixval.stamp
[ "$(cat "$stamp" 2>/dev/null)" = "$A" ] || fail "boot release $A with SDS first (fixval.stamp does not name it)"
[ -d "$GVX_HOME/data/ns" ] || fail "the install has not booted before"
ver=$(sed -n 's/^RELEASE_VERSION=//p' "$RA/release.info")
plat=$(sed -n 's/^  "platform": "\(.*\)",$/\1/p' "$RA/manifest.json")
[ -n "$ver" ] && [ -n "$plat" ] || fail "release $A names no version or platform"
BV=$ver-upgradetest
B=$BV-$plat
[ ! -e "$GVX_HOME/releases/$B" ] || fail "release $B is installed already (gvxctl release remove $B)"
U=$WORK/upgrade
D=$U/dist
RB=$D/release/$B
chmod -R u+w "$U" 2>/dev/null; rm -rf "$U"
mkdir -p "$D/release"

# ------------------------------------------------------------------ release B
say "making release $B from $A"
(cd "$GVX_HOME/releases" && tar cf - "$A") | (cd "$D/release" && tar xpf -)
mv "$D/release/$A" "$RB"
chmod -R u+w "$RB"
rm -f "$RB/release.sha256"
G=$RA/port-services/bin/gvxidx
# the script
xws=$RB/port-root/opt/XSoft/GVX/system/bin/XWSScript
grep -q '^#  Start GV$' "$xws" || fail "XWSScript has no '#  Start GV' line"
awk '/^#  Start GV$/ { print "echo upgrade-test-B > $XWS_TOPDIR/misc/upgrade-test" } { print }' "$xws" >"$U/xws" &&
    cat "$U/xws" >"$xws" || fail "cannot change XWSScript"
# the SDS program: fixval checks each program's version trailer (with the file's time), so
# B's px2.v2 is the copy fixval stamped under A
sha() { "$G" lookup "$1" "$2" | awk '{ for (i = 1; i <= NF; i++) if ($i ~ /^[0-9a-f]+$/ && length($i) == 64) print $i }'; }
pxa=$(sha "$RA/vfs-sds.idx" /opt/XSoft/SDS/scsx/bs5800/bin/px2.v2)
px=$RB/variants/sds/opt/XSoft/SDS/scsx/bs5800/bin/px2.v2
pxd=$GVX_HOME/data/sds/scsx/bs5800/bin/px2.v2
case $("$G" meta "$pxd") in *"origin=$pxa "*) ;; *) fail "no copy of px2.v2 that fixval made under $A in data/sds" ;; esac
cmp -s "$pxd" "$px" && fail "fixval's copy of px2.v2 is the same as $A's"
cp -p "$pxd" "$px" || fail "cannot change px2.v2"
# the program file the user changes
F=/opt/XSoft/GVX/msfilters/w4w611t
[ -f "$RB/root$F" ] || fail "no $F in $A"
echo '# release B' >>"$RB/root$F"
# the application
app=$RB/root/opt/XSoft/GVX/newAppls/$APP
[ -f "$app" ] || fail "no application $APP in newAppls"
head -c 512 /dev/zero >>"$app"
# the indexes, the manifest, release.info, release.sha256
for v in nosds sds; do
    "$G" attrs-of "$RA/vfs-$v.idx" "$U/attrs-$v" || fail "gvxidx attrs-of $v"
    layers="root=$RB/root"
    [ $v = sds ] && layers="$layers variants/sds=$RB/variants/sds"
    "$G" build "$RB/vfs-$v.idx" --attrs "$U/attrs-$v" $layers "port-root=$RB/port-root" || fail "gvxidx build $v"
done
head=$(sed -n '2,/^  "schema"/p' "$RA/manifest.json" | sed '$d' |
       sed -e "s/^  \"release\": \".*\",\$/  \"release\": \"$B\",/" -e "s/^  \"version\": \".*\",\$/  \"version\": \"$BV\",/")
"$G" manifest "$RB/vfs-sds.idx" "$RB/manifest.json" "$head
" || fail "gvxidx manifest"
sed -e "s/^RELEASE_ID=.*/RELEASE_ID=$B/" -e "s/^RELEASE_VERSION=.*/RELEASE_VERSION=$BV/" "$RA/release.info" >"$RB/release.info"
"$G" sums "$RB" "$RB/release.sha256" || fail "gvxidx sums"
cp "$RB/release.info" "$D/release.info"
pxb=$(sha "$RB/vfs-sds.idx" /opt/XSoft/SDS/scsx/bs5800/bin/px2.v2)
[ -n "$pxa" ] && [ "$pxa" != "$pxb" ] || fail "px2.v2 has the same hash in both releases"
pass "release $B made"

# ------------------------------------------------------------------ the user's changes under A
for f in /etc/system $F /etc/upgrade-test.user; do
    [ ! -e "$GVX_HOME/data/root$f" ] || fail "$GVX_HOME/data/root$f exists (left by an earlier run?)"
done
"$GVXCTL" sh -c "echo '# changed by the user' >> /etc/system && echo '# changed by the user' >> $F && echo mine > /etc/upgrade-test.user" ||
    fail "cannot change files under release $A"
"$GVXCTL" sh -c "tail -n 1 $F" | grep -qx '# changed by the user' || fail "the change of $F is not seen under $A"
cleanup_user() {
    rm -f "$GVX_HOME/data/root/etc/system" "$GVX_HOME/data/root$F" "$GVX_HOME/data/root/etc/upgrade-test.user"
}

# ------------------------------------------------------------------ 1: add; a running session blocks
"$GVXCTL" release add "$D" --yes || fail "release add $B"
"$GVXCTL" release list | grep -q "^  $B " || fail "release list does not show $B"
[ "$(readlink "$GVX_HOME/releases/current")" = "$A" ] || fail "release add changed the current release"
"$GVXCTL" backup create upgrade-test || fail "backup create"
bk=$(ls -t "$GVX_HOME/backups/" | grep -- "-$A-upgrade-test.tar.gz$" | head -n 1)
[ -n "$bk" ] || fail "no backup file"
start_session
"$GVXCTL" release use "$B" && fail "release use worked while a session runs"
[ "$(readlink "$GVX_HOME/releases/current")" = "$A" ] || fail "the current release changed while a session runs"
"$GVXCTL" backup create && fail "backup create worked while a session runs"
"$GVXCTL" backup restore "$bk" && fail "backup restore worked while a session runs"
wait_for 1200 "logon sheet ($A)" has_window "Logon Option Sheet" || fail "no logon sheet on $A"
[ -e "$GVX_HOME/run/misc/upgrade-test" ] && fail "release $A ran B's XWSScript"
stop_session
pass "a running session blocks release use, backup create and backup restore"

# ------------------------------------------------------------------ 2: B
"$GVXCTL" release use "$B" || fail "release use $B"
"$GVXCTL" version | grep -q "release $B " || fail "gvxctl version does not name $B"
fsl=$(wc -l <"$GVX_HOME/logs/fileservice.log" 2>/dev/null || echo 0)
start_session
wait_for 1800 "logon sheet ($B)" has_window "Logon Option Sheet" || fail "no logon sheet on $B (see $GVX_HOME/logs)"
[ "$(cat "$GVX_HOME/run/misc/upgrade-test" 2>/dev/null)" = upgrade-test-B ] || fail "B's XWSScript did not run"
# (a new version of an installed application overwrites the loader's file)
napp=$(grep -c -e "^Unix file = $APP, .*copied into loader" -e "^Unix file = $APP, .*overwrote same name file in loader" "$GVX_HOME/logs/install.log" 2>/dev/null)
stop_session
[ "$(cat "$stamp")" = "$B" ] || fail "fixval did not run for $B (fixval.stamp: $(cat "$stamp"))"
tail -n +$((fsl + 1)) "$GVX_HOME/logs/fileservice.log" | grep -q "Can't find init script" &&
    fail "fixval found no /tmp/init.root (logs/fileservice.log)"
"$GVXCTL" sh -c 'tail -n 1 /opt/XSoft/SDS/scsx/bs5800/bin/px2.v2' | grep -aq '#VCS/' || fail "px2.v2 has no trailer under $B"
[ "$("$GVXCTL" sh -c 'cat /opt/XSoft/SDS/scsx/bs5800/bin/px2.v2' | cksum)" = "$(cksum <"$GVX_HOME/releases/$B/variants/sds/opt/XSoft/SDS/scsx/bs5800/bin/px2.v2")" ] ||
    fail "the guest's px2.v2 is not B's"
# (the copy made under A is hidden, or fixval replaced it with a copy of B's)
o=$("$G" meta "$GVX_HOME/data/sds/scsx/bs5800/bin/px2.v2")
case $o in *"origin=$pxa "* | *"origin=$pxb "*) ;; *) fail "px2.v2's copy is neither A's nor B's (meta: $o)" ;; esac
[ "${napp:-0}" -ge 1 ] || fail "the new version of $APP was not installed (install.log)"
"$GVXCTL" sh -c "ls /opt/XSoft/GVX/newAppls" | grep -qx "$APP" && fail "$APP is still in newAppls"
[ "$("$GVXCTL" sh -c "cat $F")" = "$(cat "$GVX_HOME/releases/$B/root$F")" ] || fail "B's $F is hidden by the copy made under $A"
"$GVXCTL" sh -c 'tail -n 1 /etc/system' | grep -qx '# changed by the user' || fail "the user's /etc/system was not kept"
[ "$("$GVXCTL" sh -c 'cat /etc/upgrade-test.user')" = mine ] || fail "the user's file was not kept"
pass "release $B: its script and program in effect, fixval ran, $APP installed again, user data kept"

# ------------------------------------------------------------------ 3: back to A
"$GVXCTL" release use "$A" || fail "release use $A"
start_session
wait_for 1800 "logon sheet ($A)" has_window "Logon Option Sheet" || fail "no logon sheet on $A after the flip back"
[ -e "$GVX_HOME/run/misc/upgrade-test" ] && fail "release $A ran B's XWSScript"
stop_session
[ "$(cat "$stamp")" = "$A" ] || fail "fixval did not run for $A again"
o=$("$G" meta "$GVX_HOME/data/sds/scsx/bs5800/bin/px2.v2")
case $o in *"origin=$pxa "*) ;; *) fail "px2.v2's copy was not made from A's program (meta: $o)" ;; esac
"$GVXCTL" sh -c "tail -n 1 $F" | grep -qx '# changed by the user' || fail "the user's change of $F is not back under $A"
[ "$("$GVXCTL" sh -c 'cat /etc/upgrade-test.user')" = mine ] || fail "the user's file was not kept"
pass "back on release $A: its files in effect, the user's changes kept"

# ------------------------------------------------------------------ 4: remove
"$GVXCTL" release remove "$A" && fail "the current release was removed"
"$GVXCTL" release remove "$B" || fail "release remove $B"
[ ! -e "$GVX_HOME/releases/$B" ] || fail "releases/$B is still there"
cleanup_user
rm -f "$GVX_HOME/backups/$bk"
chmod -R u+w "$U"; rm -rf "$U"
"$GVXCTL" doctor || fail "gvxctl doctor"
pass "upgrade flip $A -> $B -> $A"
