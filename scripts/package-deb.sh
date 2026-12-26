#!/bin/bash
# From a tested build, produce one local Debian binary package under builddir/.
# No arguments or root access. Fail before publishing on ABI, layout, test or dependency errors.
set -euo pipefail
cd "$(dirname "$0")/.."
umask 022
version=$(<VERSION)
arch=$(dpkg --print-architecture)
triplet=$(dpkg-architecture -qDEB_HOST_MULTIARCH)
plugins="/usr/lib/$triplet/qt6/plugins"
[[ "$(qtpaths6 --plugin-dir)" == "$plugins" ]] || { echo 'Unexpected Qt plugin root' >&2; exit 2; }
[[ "$(dpkg-query -W -f='${Version}' kwin-wayland)" == 4:6.6.7-* ]] || exit 2
ctest --test-dir builddir --no-tests=error --output-on-failure
tmp=$(mktemp -d "$PWD/builddir/deb-XXXXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
target="$PWD/builddir/kworkspacerecall_${version}_${arch}.deb"
stage="$tmp/package"
DESTDIR="$stage" cmake --install builddir --prefix /usr
desktop-file-validate "$stage/usr/share/applications/org.kde.KWorkspaceRecall.desktop"
install -Dm644 packaging/debian/control "$tmp/debian/control"
cd "$tmp"
mkdir -p package/DEBIAN
# Scan the three shipped ELF objects against the local distribution's symbols and shlibs files.
dpkg-shlibdeps -Tdebian/substvars \
    "package$plugins/kwin/plugins/kworkspacerecall.so" \
    "package$plugins/plasma/kcms/systemsettings/kcm_kworkspacerecall.so" \
    package/usr/libexec/kworkspacerecall/kworkspacerecall-service
printf 'kworkspacerecall (%s) local; urgency=medium\n\n  * Local desktop build.\n\n -- KWorkspaceRecall Local Build <local@kworkspacerecall.invalid>  %s\n' \
    "$version" "$(date -R)" >debian/changelog
dpkg-gencontrol -pkworkspacerecall -Ppackage
(cd package && find usr -type f -print0 | LC_ALL=C sort -z | xargs -0 md5sum > DEBIAN/md5sums)
dpkg-deb --root-owner-group --build package result.deb
[[ "$(dpkg-deb -f result.deb Version)" == "$version" ]]
mv -f -- result.deb "$target"
printf '%s\n' "$target"
