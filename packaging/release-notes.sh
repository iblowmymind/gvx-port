#!/bin/sh
# release-notes.sh TAG: print the change list of TAG's release notes, one line per commit since
# the previous vX.Y.Z tag.  Run it in a full clone.
set -eu

TAG=$1
LIMIT=100

PREVIOUS=$(git describe --tags --match 'v[0-9]*' --abbrev=0 "$TAG^" 2>/dev/null || true)
RANGE=${PREVIOUS:+$PREVIOUS..}$TAG
COUNT=$(git rev-list --no-merges --count "$RANGE")

printf '## %s\n\n' "Changes${PREVIOUS:+ since $PREVIOUS}"
if [ "$COUNT" -eq 0 ]; then
    echo "- No commits since the previous release"
else
    git log --no-merges --format='- %s (%h)' -n "$LIMIT" "$RANGE"
    [ "$COUNT" -le "$LIMIT" ] || echo "- and $((COUNT - LIMIT)) earlier commits"
fi
