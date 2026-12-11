#!/bin/sh
# check-redirect.sh REDIRECT_H OBJECT...
# Every C library function that vfs/redirect.h redirects must not be referenced by the
# vendored objects of gvsh: a reference means a call that escaped the redirection (a
# function's address taken, a header included after the macros were undefined, ...) and
# would act on the host's files instead of the guest's view.
set -eu
h=$1; shift
names=$(sed -n 's/^#define \([a-z_0-9]*\)(.*gvx_r_.*/\1/p' "$h" | sort -u)
[ -n "$names" ] || { echo "check-redirect: no redirections found in $h" >&2; exit 1; }
used=$(nm -u "$@" | awk 'NF { s = $NF; sub(/^_/, "", s); sub(/@.*/, "", s); print s }' | sort -u)
bad=$(printf '%s\n' "$used" | grep -Fx "$names" || true)
if [ -n "$bad" ]; then
    echo "check-redirect: the vendored code of gvsh calls these directly:" >&2
    printf '  %s\n' $bad >&2
    exit 1
fi
echo "check-redirect: $(printf '%s\n' "$names" | wc -l | tr -d ' ') functions redirected, no direct calls in $# objects"
