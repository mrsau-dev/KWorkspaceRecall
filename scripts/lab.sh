#!/bin/bash
# Run the packaged binaries on a private bus and virtual display. Accept 1..100 replay cycles.
# Use WR_INSTALLED=1 to exercise /usr directly. Default to a read-only view of the built .deb.
# Missing packages, unsupported namespaces and failed assertions return nonzero without a live fallback.
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
ulimit -c 0
[[ "$(dpkg-query -W -f='${Version}' kwin-wayland)" == 4:6.6.7-* ]] || exit 2
root="$(mktemp -d /tmp/kwr-lab-XXXXXXXX)"
trap 'rm -rf -- "$root"' EXIT
mkdir -m 700 "$root/runtime"
scratch=()
bus_options=()
if [[ -n "${WR_XCB:-}" ]]; then
    # Allow lock files and X11 sockets only inside the private mount namespace.
    # Keep access to the disposable bus socket that dbus-run-session creates before bwrap.
    sed -e "s|unix:tmpdir=/tmp|unix:dir=$root/runtime|" \
        -e 's|<includedir>session.d|<includedir>/usr/share/dbus-1/session.d|' \
        /usr/share/dbus-1/session.conf > "$root/session.conf"
    bus_options=(--config-file="$root/session.conf")
    mkdir -m 1700 "$root/x11"
    # The virtual display has no GPU devices. Use the software renderer inside this test only.
    scratch=(--tmpfs /tmp --bind "$root/x11" /tmp/.X11-unix --setenv XWAYLAND_NO_GLAMOR 1)
    mesa=/usr/share/glvnd/egl_vendor.d/50_mesa.json
    if [[ -f "$mesa" ]]; then
        scratch+=(--setenv __EGL_VENDOR_LIBRARY_FILENAMES "$mesa")
    fi
fi
overlay=()
if [[ "${WR_INSTALLED:-}" != 1 ]]; then
    deb="builddir/kworkspacerecall_$(<VERSION)_$(dpkg --print-architecture).deb"
    dpkg-deb -x "$deb" "$root/package"
    # Keep the original KWin executable on its native mount so its file capabilities remain valid.
    overlay=(--overlay-src /usr --overlay-src "$root/package/usr" --ro-overlay /usr
             --ro-bind /usr/bin/kwin_wayland /usr/bin/kwin_wayland)
fi
env -i PATH=/usr/bin LANG=C.UTF-8 XDG_MENU_PREFIX=plasma- HOME="$root" XDG_RUNTIME_DIR="$root/runtime" \
    WR_PEER_ID="${WR_PEER_ID:-}" WR_CONFLICT="${WR_CONFLICT:-}" WR_TILES="${WR_TILES:-}" WR_RETRY="${WR_RETRY:-}" \
    WR_STAGGERED="${WR_STAGGERED:-}" WR_PROJECTS="${WR_PROJECTS:-}" WR_MISSING="${WR_MISSING:-}" \
    WR_HISTORY="${WR_HISTORY:-}" KWORKSPACERECALL_ARMED=1 WR_PRIVATE="$root" WR_XCB="${WR_XCB:-}" WR_BASELINE="${WR_BASELINE:-}" WR_STATES="${WR_STATES:-}" \
    TMPDIR="$root" dbus-run-session "${bus_options[@]}" -- bwrap --die-with-parent --ro-bind / / --dev /dev --proc /proc \
        "${scratch[@]}" --bind "$root" "$root" "${overlay[@]}" -- python3 -u tests/lab.py "${1:-1}"
