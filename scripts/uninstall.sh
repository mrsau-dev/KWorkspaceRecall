#!/bin/bash
# Remove only manifest-owned files under the checkout's staging directory. Preserve other data.
# Reject symlinked prefixes, unexpected paths or missing manifests without traversing them.
set -euo pipefail
cd "$(dirname "$0")/.."
prefix="$PWD/local"
manifest="$prefix/.workspace-restore-manifest"
[[ -f "$manifest" && ! -L "$manifest" && ! -L "$prefix" ]] || exit 2
mapfile -t files < "$manifest"
for file in "${files[@]}"; do
    [[ "$file" == "$prefix/"* && "$(realpath -m -- "$file")" == "$file" ]] || exit 3
done
rm -f -- "${files[@]}" "$manifest"
find "$prefix" -depth -type d -empty -delete
