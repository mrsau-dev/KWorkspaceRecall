#!/bin/bash
# Remove only manifest-owned files under the checkout's staging directory. Preserve other data.
# Reject symlinked prefixes, unexpected paths or missing manifests without traversing them.
set -euo pipefail
cd "$(dirname "$0")/.."
prefix="$PWD/local"
manifest="$prefix/.kworkspacerecall-manifest"
[[ -f "$manifest" && ! -L "$manifest" && ! -L "$prefix" ]] || exit 2
# A changed list must never authorize deletion of an unrelated file in this staging prefix.
cmp -s -- "$manifest" builddir/install_manifest.txt || exit 3
mapfile -t files < "$manifest"
for file in "${files[@]}"; do
    [[ "$file" == "$prefix/"* && "$(realpath -m -- "$file")" == "$file" ]] || exit 3
done
rm -f -- "${files[@]}" "$manifest"
# Remove only empty ancestors of manifest entries. Other empty directories belong to their creator.
for file in "${files[@]}"; do
    dir=${file%/*}
    while [[ "$dir" == "$prefix/"* && -d "$dir" ]]; do
        rmdir --ignore-fail-on-non-empty -- "$dir"
        dir=${dir%/*}
    done
done
rmdir --ignore-fail-on-non-empty -- "$prefix"
