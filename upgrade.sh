#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build as the invoking Plasma user. Only APT receives administrator privileges.
set -euo pipefail
cd "$(dirname "$0")"
[[ $# == 0 || ( $# == 1 && $1 == --check ) ]] || { echo 'Usage: upgrade.sh [--check]' >&2; exit 2; }
(( EUID != 0 )) || { echo 'Run as your normal desktop user.' >&2; exit 1; }
[[ ${XDG_SESSION_TYPE:-} == wayland && :${XDG_CURRENT_DESKTOP:-}: == *:KDE:* ]] &&
    systemctl --user is-active --quiet plasma-kwin_wayland.service ||
    { echo 'Use Konsole in a running Plasma Wayland session.' >&2; exit 1; }
runtime=$(dpkg-query -W -f='${Version}' libkwin6)
[[ $runtime == 4:6.6.7-* && $(dpkg-query -W -f='${Version}' kwin-wayland) == "$runtime" ]] ||
    { echo 'This build requires matching KWin Wayland and libkwin6 packages at 6.6.7.' >&2; exit 1; }

# Resolve missing build and lab tools. With --check or without consent, list them and stop before APT writes.
ensure_tools() {
    local pair pkg answer
    local -a missing=()
    for pair in g++:build-essential make:make cmake:cmake doxygen:doxygen curl:curl tar:tar xz:xz-utils \
        python3:python3 dpkg-shlibdeps:dpkg-dev bwrap:bubblewrap dbus-run-session:dbus-daemon \
        qtpaths6:qt6-base-dev-tools desktop-file-validate:desktop-file-utils kstart:kde-cli-tools \
        kreadconfig6:libkf6config-bin kbuildsycoca6:libkf6service-bin qdbus6:qdbus-qt6; do
        command -v "${pair%:*}" >/dev/null || missing+=("${pair#*:}")
    done
    for pkg in python3-dbus python3-gi gir1.2-glib-2.0 libqt6sql6-sqlite libqt6test6 qt6-wayland; do
        [[ $(dpkg-query -W -f='${db:Status-Status}' "$pkg" 2>/dev/null) == installed ]] || missing+=("$pkg")
    done
    if (( ${#missing[@]} )); then
        echo "Missing Ubuntu packages: ${missing[*]}"
        [[ ${1:-} != --check ]] &&
            read -r -p 'Install these packages with APT? [y/N] ' answer </dev/tty &&
            [[ ${answer,,} == y || ${answer,,} == yes ]] || return 1
        sudo apt-get update </dev/tty
        sudo apt-get --no-remove install "${missing[@]}" </dev/tty
    fi
}

# Obtain the exact private KWin headers in a temporary directory. Verify Ubuntu's source archive hash
# and the SDK version before building. Optional SDK and KWIN_SOURCE point to existing developer trees.
prepare_headers() {
    if [[ -z ${SDK:-} && -r /usr/include/kwin/config-kwin.h && -r /usr/include/KF6/KCMUtils/KCModule ]]; then
        SDK=/usr
    fi
    if [[ -z ${SDK:-} ]]; then
        mkdir "$scratch/headers"
        (
            cd "$scratch/headers"
            apt-get -qq download "kwin-dev=$runtime" qt6-base-dev qt6-base-dev-tools qt6-declarative-dev \
                libkf6{config,configwidgets,coreaddons,globalaccel,i18n,kcmutils,widgetsaddons,windowsystem}-dev \
                lib{drm,egl,epoxy,gl,wayland,xkbcommon}-dev \
                libxcb-{composite0,damage0,icccm4,keysyms1,randr0,render0,shape0,sync,xfixes0,xinput,xkb}-dev
            for pkg in ./*.deb; do dpkg-deb -x "$pkg" "$scratch/sdk"; done
        )
        SDK="$scratch/sdk/usr"
    fi
    export SDK
    grep -Fqx '#define KWIN_PLUGIN_VERSION_STRING "6.6.7"' "$SDK/include/kwin/config-kwin.h" ||
        { echo 'KWin SDK mismatch.' >&2; return 1; }
    if [[ -z ${KWIN_SOURCE:-} ]]; then
        curl -q --proto '=https' --proto-redir '=https' -fsSL --retry 2 --connect-timeout 15 \
            'https://archive.ubuntu.com/ubuntu/pool/universe/k/kwin/kwin_6.6.7.orig.tar.xz' -o "$scratch/kwin.tar.xz"
        (cd "$scratch" && echo '7a395f043d299cd0c6fe985f9dbdcd02eadb2f3d4281aed3acf1c1c5297c355f  kwin.tar.xz' | sha256sum -c -)
        tar --no-same-owner -xJf "$scratch/kwin.tar.xz" -C "$scratch"
        KWIN_SOURCE="$scratch/kwin-6.6.7"
    fi
}

# Install this checkout's tested package, allowing the documented reset only for known development builds.
# Keep existing activation and settings. Any failed package operation stops before account changes.
install_package() {
    local version installed archive action=enable
    version=$(<VERSION)
    archive="$PWD/builddir/kworkspacerecall_${version}_$(dpkg --print-architecture).deb"
    [[ $(dpkg-deb -f "$archive" Package) == kworkspacerecall && $(dpkg-deb -f "$archive" Version) == "$version" ]]
    installed=$(dpkg-query -W -f='${Version}' kworkspacerecall 2>/dev/null || true)
    if [[ -n $installed ]] && dpkg --compare-versions "$installed" gt "$version"; then
        [[ $version =~ ^0\.0\.[012]$ && $installed =~ ^0\.(2\.[01]|3\.0)$ ]] ||
            { echo "A newer version ($installed) is installed. Stopping." >&2; return 1; }
        echo "Version reset from development build $installed to $version. APT will show a downgrade."
    fi
    sudo apt-get --no-remove --reinstall install "$archive" </dev/tty
    [[ $(dpkg-query -W -f='${Status} ${Version}' kworkspacerecall) == "install ok installed $version" ]]
    if [[ -e $HOME/.config/systemd/user/workspace-restore.service ]]; then action=migrate; fi
    /usr/bin/kworkspacerecall "$action"
    echo 'KWorkspaceRecall is installed. Sign out and back in when convenient to load the update.'
}

echo '[1/4] Checking tools…'
ensure_tools "$@"
cache="${XDG_CACHE_HOME:-$HOME/.cache}/kworkspacerecall"
mkdir -p "$cache"
scratch=$(mktemp -d "$cache/build.XXXXXXXX")
trap 'rm -rf -- "$scratch"' EXIT
echo '[2/4] Preparing matching KWin headers…'
prepare_headers
echo '[3/4] Building and testing on a private desktop…'
scripts/build.sh -DKWIN_SOURCE="$KWIN_SOURCE"
scripts/package-deb.sh
unset WR_INSTALLED WR_TILES WR_PEER_ID WR_XCB WR_STATES WR_BASELINE WR_RETRY WR_STAGGERED WR_PROJECTS WR_HISTORY WR_MISSING WR_CONFLICT
scripts/lab.sh 1
WR_STAGGERED=1 scripts/lab.sh 1
WR_PROJECTS=1 scripts/lab.sh 1
WR_HISTORY=1 scripts/lab.sh 1
WR_MISSING=1 scripts/lab.sh 1
WR_RETRY=1 scripts/lab.sh 1
if [[ ${1:-} == --check ]]; then echo 'Checks passed. Nothing was installed.'; exit 0; fi
echo '[4/4] Installing the tested Debian package…'
install_package
