#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Permanent entry point for Plasma users. Only a validated tag supplies the build and install driver.
set -euo pipefail

# Print the highest stable tag as X.Y.Z, or validate the single explicit pin without a lookup.
# Read only the public tag list. A failed page, invalid pin or empty result stops installation.
resolve_version() {
    python3 -I - "$@" <<'PY'
import json
import re
import subprocess
import sys

number = r"(0|[1-9][0-9]*)"
stable = re.compile(r"v" + r"\.".join([number] * 3))

if len(sys.argv) == 2:
    pin = sys.argv[1].removeprefix("v")
    if not stable.fullmatch("v" + pin):
        sys.exit("Expected --version X.Y.Z or --version vX.Y.Z.")
    print(pin)
    sys.exit(0)

# GitHub's tag order is not a version comparison. Check every page before choosing a release.
best = None
page = 1
while True:
    url = f"https://api.github.com/repos/mrsau-dev/KWorkspaceRecall/tags?per_page=100&page={page}"
    try:
        data = subprocess.check_output([
            "curl", "-q", "--proto", "=https", "--proto-redir", "=https",
            "--retry", "2", "--connect-timeout", "15", "--max-time", "45", "-fsSL", url
        ])
        tags = json.loads(data)
        if not isinstance(tags, list) or len(tags) > 100:
            raise ValueError
        for tag in tags:
            if not isinstance(tag, dict) or not isinstance(tag.get("name"), str):
                raise ValueError
            match = stable.fullmatch(tag["name"])
            if match:
                version = tuple(map(int, match.groups()))
                if best is None or version > best:
                    best = version
    except (OSError, subprocess.CalledProcessError, ValueError):
        sys.exit("Cannot read the stable tags from GitHub. Retry later or specify --version X.Y.Z.")
    if len(tags) < 100:
        break
    page += 1

if best is None:
    sys.exit("No stable KWorkspaceRecall tag was found.")
print(".".join(map(str, best)))
PY
}

# Accept --check and an optional --version in either order. Resolve once, unpack privately,
# then forward only --check to the tagged driver. Return its status and clean up on every exit.
install_release() (
    local -a pin=() options=()
    local usage='Usage: install.sh [--version X.Y.Z] [--check]'
    while (( $# )); do
        case "$1" in
            --version)
                (( $# >= 2 && ${#pin[@]} == 0 )) || { echo "$usage" >&2; return 2; }
                pin=("$2")
                shift 2
                ;;
            --check)
                (( ${#options[@]} == 0 )) || { echo "$usage" >&2; return 2; }
                options=(--check)
                shift
                ;;
            -h|--help) echo "$usage"; return 0 ;;
            *) echo "$usage" >&2; return 2 ;;
        esac
    done
    (( EUID != 0 )) || { echo 'Run as your desktop user without sudo.' >&2; return 1; }
    [[ ${XDG_SESSION_TYPE:-} == wayland && :${XDG_CURRENT_DESKTOP:-}: == *:KDE:* ]] ||
        { echo 'Run in a Plasma Wayland session.' >&2; return 1; }
    command -v python3 >/dev/null || { echo 'Install Python 3 first.' >&2; return 1; }
    local version cache staging root
    version=$(resolve_version "${pin[@]}")
    cache="${XDG_CACHE_HOME:-$HOME/.cache}/kworkspacerecall"
    mkdir -p "$cache"
    staging=$(mktemp -d "$cache/release.XXXXXXXX")
    trap 'rm -rf -- "$staging"' EXIT
    echo "Downloading KWorkspaceRecall v$version…"
    curl -q --proto '=https' --proto-redir '=https' --retry 2 --connect-timeout 15 -fsSL \
        "https://codeload.github.com/mrsau-dev/KWorkspaceRecall/tar.gz/refs/tags/v$version" \
        -o "$staging/source.tar.gz"
    tar --no-same-owner -xzf "$staging/source.tar.gz" -C "$staging"
    root="$staging/KWorkspaceRecall-$version"
    [[ -f $root/VERSION && $(<"$root/VERSION") == "$version" && -f $root/upgrade.sh ]] ||
        { echo 'Unrecognized release archive.' >&2; return 1; }
    bash "$root/upgrade.sh" "${options[@]}"
)

install_release "$@"
