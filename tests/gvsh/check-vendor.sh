#!/bin/sh
# check-vendor.sh DIR...
# Each vendored tree's files must be the ones its SHA256SUMS lists, unchanged, and nothing
# else (besides SHA256SUMS and VENDOR).
set -eu
if command -v sha256sum >/dev/null 2>&1; then sum="sha256sum"; else sum="shasum -a 256"; fi
for d in "$@"; do
    [ -f "$d/SHA256SUMS" ] && [ -f "$d/VENDOR" ] || { echo "check-vendor: $d has no SHA256SUMS or VENDOR" >&2; exit 1; }
    (cd "$d" && $sum -c --quiet SHA256SUMS) || { echo "check-vendor: $d differs from its SHA256SUMS" >&2; exit 1; }
    extra=$(cd "$d" && find . -type f ! -name SHA256SUMS ! -name VENDOR | sed 's|^\./||' | LC_ALL=C sort |
            awk 'NR == FNR { listed[$2] = 1; next } !($0 in listed)' SHA256SUMS -)
    [ -z "$extra" ] || { echo "check-vendor: $d has files SHA256SUMS does not list:" >&2; echo "$extra" >&2; exit 1; }
    echo "check-vendor: $d: $(wc -l < "$d/SHA256SUMS" | tr -d ' ') files as released"
done
