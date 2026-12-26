#!/bin/bash
# Run the packaged binaries on a private bus and virtual display. Accept 1..100 replay cycles.
# Use WR_INSTALLED=1 to exercise /usr directly. Default to a read-only view of the built .deb.
# Missing packages, unsupported namespaces and failed assertions return nonzero without a live fallback.
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
ulimit -c 0
[[ "$(dpkg-query -W -f='${Version}' kwin-wayland)" == 4:6.6.7-* ]] || exit 2
root="$(mktemp -d)"
trap 'rm -rf -- "$root"' EXIT
mkdir -m 700 "$root/runtime"
overlay=()
if [[ "${WR_INSTALLED:-}" != 1 ]]; then
    deb="builddir/kworkspacerecall_$(<VERSION)_$(dpkg --print-architecture).deb"
    dpkg-deb -x "$deb" "$root/package"
    # Keep the original KWin executable on its native mount so its file capabilities remain valid.
    overlay=(--overlay-src /usr --overlay-src "$root/package/usr" --ro-overlay /usr
             --ro-bind /usr/bin/kwin_wayland /usr/bin/kwin_wayland)
fi
env -i PATH=/usr/bin LANG=C.UTF-8 HOME="$root" XDG_RUNTIME_DIR="$root/runtime" \
    WR_PEER_ID="${WR_PEER_ID:-}" WR_CONFLICT="${WR_CONFLICT:-}" \
    KWORKSPACERECALL_ARMED=1 WR_PRIVATE="$root" WR_XCB="${WR_XCB:-}" WR_BASELINE="${WR_BASELINE:-}" WR_STATES="${WR_STATES:-}" \
    TMPDIR="$root" dbus-run-session -- bwrap --die-with-parent --ro-bind / / --dev /dev --proc /proc --bind "$root" "$root" \
        "${overlay[@]}" -- python3 -u tests/lab.py "${1:-1}"
