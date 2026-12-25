#!/bin/bash
# Install a reviewable, inactive package into this checkout only. Reject mismatched private ABIs.
# Exit 2 indicates incompatible runtime, 3 means the staging prefix is already in use.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ "$(dpkg-query -W -f='${Version}' kwin-wayland)" == 4:6.6.7-* ]] || exit 2
[[ ! -e local && ! -L local ]] || exit 3
ctest --test-dir builddir --no-tests=error --output-on-failure
cmake --install builddir --prefix "$PWD/local"
# Only files from this exact installation can be removed by the companion script.
cp builddir/install_manifest.txt local/.workspace-restore-manifest
