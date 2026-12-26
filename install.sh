#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Piped entry point. Run the tagged installer only after downloading and checking the complete archive.
set -euo pipefail

# Accept an optional --check for a build without application installation. Stage files privately, delegate
# to the release driver, and return its status. Failure before extraction leaves this account untouched.
install_release() {
    local version=0.0.0
    [[ $# == 0 || ( $# == 1 && $1 == --check ) ]] || { echo 'Usage: install.sh [--check]' >&2; return 2; }
    (( EUID != 0 )) || { echo 'Run as your desktop user without sudo.' >&2; return 1; }
    [[ ${XDG_SESSION_TYPE:-} == wayland && :${XDG_CURRENT_DESKTOP:-}: == *:KDE:* ]] ||
        { echo 'Run in a Plasma Wayland session.' >&2; return 1; }
    local cache="${XDG_CACHE_HOME:-$HOME/.cache}/kworkspacerecall"
    mkdir -p "$cache"
    staging=$(mktemp -d "$cache/release.XXXXXXXX")
    trap 'rm -rf -- "$staging"' EXIT
    echo "Downloading KWorkspaceRecall v$version…"
    curl -q --proto '=https' --proto-redir '=https' --retry 2 --connect-timeout 15 -fsSL \
        "https://codeload.github.com/mrsau-dev/KWorkspaceRecall/tar.gz/refs/tags/v$version" \
        -o "$staging/source.tar.gz"
    tar --no-same-owner -xzf "$staging/source.tar.gz" -C "$staging"
    local root="$staging/KWorkspaceRecall-$version"
    [[ -f $root/VERSION && $(<"$root/VERSION") == "$version" && -f $root/upgrade.sh ]] ||
        { echo 'Unrecognized release archive.' >&2; return 1; }
    bash "$root/upgrade.sh" "$@"
}

install_release "$@"
