#!/bin/sh
# failed-start.sh: a start that cannot work exits non-zero and leaves nothing behind:
#   - an X display that cannot be opened
#   - sds = true with a release that has no variants/sds (a copy of the install whose
#     release links to the real one's parts, without the variant)
#   - the NetHub port taken by a program that is not a hub (nc with a banner; needs
#     backend = "nethub" and server = "on", the defaults)
. "$(dirname "$0")/lib.sh"
"$(dirname "$0")/snapshot.sh" failed >/dev/null

# an unusable display
if "$GVXCTL" start --display :97 >"$WORK/failed1.out" 2>&1; then fail "a start on display :97 succeeded"; fi
grep -q 'cannot open the X display' "$WORK/failed1.out" || fail "no message about the display: $(cat "$WORK/failed1.out")"
"$(dirname "$0")/clean.sh" 15 failed || exit 1
pass "failed start: unusable display"

# no variants/sds although the configuration asks for it
fake=$WORK/no-sds-install
rm -rf "$fake"
rel=$(cd "$GVX_HOME/releases/current" && pwd -P)
id=$(basename "$rel")
mkdir -p "$fake/releases/$id" "$fake/config" "$fake/data" "$fake/logs"
for f in "$rel"/*; do
    case $(basename "$f") in variants) ;; *) ln -s "$f" "$fake/releases/$id/" ;; esac
done
ln -s "$id" "$fake/releases/current"
sed 's/^sds = false/sds = true /' "$GVX_HOME/config/gvx-port.toml" >"$fake/config/gvx-port.toml"
if GVX_HOME=$fake "$GVXCTL" start --display "$DISPLAY" >"$WORK/failed2.out" 2>&1; then
    GVX_HOME=$fake "$GVXCTL" stop >/dev/null 2>&1
    fail "a start without variants/sds succeeded"
fi
grep -q 'no variants/sds' "$WORK/failed2.out" || fail "no message about the variant: $(cat "$WORK/failed2.out")"
GVX_HOME=$fake "$(dirname "$0")/clean.sh" 15 failed || exit 1
rm -rf "$fake"
pass "failed start: sds without variants/sds"

# the NetHub port taken by a program that is not a NetHub
cfg=$("$GVXCTL" config show)
if echo "$cfg" | grep -q '^backend = "nethub"' && echo "$cfg" | grep -q '^server = "on"' &&
   ! echo "$cfg" | grep -q '^standalone = true'; then
    need nc
    port=$(echo "$cfg" | sed -n '/^\[nethub\]/,/^\[/s/^port = //p')
    listen=$(echo "$cfg" | sed -n '/^\[nethub\]/,/^\[/s/^listen = "\(.*\)"/\1/p')
    { printf 'SSH-2.0-not-a-hub\r\n'; sleep 5; } | nc -l "$listen" "$port" >/dev/null 2>&1 &
    ncpid=$!
    sleep 1
    if "$GVXCTL" start --display "$DISPLAY" >"$WORK/failed3.out" 2>&1; then
        "$GVXCTL" stop >/dev/null 2>&1; kill $ncpid 2>/dev/null
        fail "a start with a non-hub on the NetHub port succeeded"
    fi
    kill $ncpid 2>/dev/null
    grep -q 'is not a NetHub' "$WORK/failed3.out" || fail "no message about the NetHub port: $(cat "$WORK/failed3.out")"
    "$(dirname "$0")/clean.sh" 15 failed || exit 1
    pass "failed start: NetHub port taken by a program that is not a hub"
else
    say "skipped: NetHub port taken by a non-hub (backend is not nethub with server = on)"
fi
