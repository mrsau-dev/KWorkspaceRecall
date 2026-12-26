#!/bin/bash
# Start a private, temporary user environment. The test has no access to the login bus or display.
# Pass an optional number of shuffled virtual KWin launches (1..100).
set -euo pipefail
umask 077
ulimit -c 0
[[ "$(dpkg-query -W -f='${Version}' kwin-wayland)" == 4:6.6.7-* ]] || exit 2
root="$(mktemp -d)"
trap 'rm -rf -- "$root"' EXIT
mkdir -m 700 "$root/runtime"
env -i PATH=/usr/bin LANG=C.UTF-8 HOME="$root" XDG_RUNTIME_DIR="$root/runtime" \
    QT_PLUGIN_PATH="${WR_PROBE_PATH:-$PWD/builddir}" WR_PEER_ID="${WR_PEER_ID:-}" \
    KWORKSPACERECALL_ARMED=1 WR_PRIVATE="$root" WR_XCB="${WR_XCB:-}" WR_BASELINE="${WR_BASELINE:-}" WR_STATES="${WR_STATES:-}" \
    dbus-run-session -- python3 -u tests/lab.py "${1:-1}"
