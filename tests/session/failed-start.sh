#!/bin/sh
# failed-start.sh: a start that cannot work exits non-zero and leaves nothing behind:
#   - an X display that cannot be opened
#   - sds = true with a release that has no variants/sds (a copy of the install whose
#     release links to the real one's parts, without the variant)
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
