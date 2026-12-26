#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Permanent entry point for Plasma users. Only a validated tag supplies the build and install driver.
set -euo pipefail

# Print the highest stable tag as X.Y.Z, or validate the single explicit pin without a lookup.
# Use only a complete public tag list. An invalid pin or unresolved version stops installation.
resolve_version() {
    python3 -I - "$@" <<'PY'
import json
import os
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


def api_tags():
    """Yield every public tag name. A bad page or failed download aborts the entire lookup."""
    page = 1
    while True:
        url = f"https://api.github.com/repos/mrsau-dev/KWorkspaceRecall/tags?per_page=100&page={page}"
        data = subprocess.check_output([
            "curl", "-q", "--proto", "=https", "--proto-redir", "=https",
            "--retry", "2", "--connect-timeout", "15", "--max-time", "45", "-fsL", url
        ])
        tags = json.loads(data)
        if not isinstance(tags, list) or len(tags) > 100:
            raise ValueError
        for tag in tags:
            if not isinstance(tag, dict) or not isinstance(tag.get("name"), str):
                raise ValueError
            yield tag["name"]
        if len(tags) < 100:
            return
        page += 1


def git_tags():
    """Read all remote tag names via public Git HTTPS. Never clone or prompt for credentials.

    Raise on a missing Git client, a timeout, invalid output or a failed network request.
    """
    data = subprocess.check_output([
        "git", "-c", "credential.helper=", "ls-remote", "--refs", "--tags",
        "https://github.com/mrsau-dev/KWorkspaceRecall.git", "refs/tags/v*"
    ], env=dict(os.environ, GIT_TERMINAL_PROMPT="0"), timeout=45)
    for line in data.splitlines():
        _, ref = line.split(b"\t", 1)
        if not ref.startswith(b"refs/tags/"):
            raise ValueError
        yield ref[len(b"refs/tags/"):].decode("utf-8", errors="replace")


def newest(names):
    """Return the highest numeric stable version tuple from a full iterator or None. Errors propagate."""
    versions = (tuple(map(int, match.groups())) for name in names if (match := stable.fullmatch(name)))
    return max(versions, default=None)


try:
    try:
        best = newest(api_tags())
    except subprocess.CalledProcessError as error:
        # curl returns 22 on HTTP errors, including GitHub's unauthenticated API rate limit.
        # Discard any earlier pages and resolve the entire set again over Git HTTPS.
        if error.returncode != 22:
            raise
        print("GitHub API unavailable. Checking public Git tags instead…", file=sys.stderr)
        best = newest(git_tags())
except (OSError, subprocess.SubprocessError, ValueError):
    sys.exit("Cannot read the stable tags from GitHub. Retry later or specify --version X.Y.Z.")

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
