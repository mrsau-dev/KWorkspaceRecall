#!/bin/bash
# Exercise the built package in a disposable dpkg database. No arguments and no real package operations.
# Abort on an unexpected payload, unpack/reinstall error, failed checksum or removal of foreign files.
set -euo pipefail
cd "$(dirname "$0")/.."
root=$(mktemp -d)
trap 'rm -rf -- "$root"' EXIT
deb="$PWD/builddir/kworkspacerecall_$(<VERSION)_$(dpkg --print-architecture).deb"
[[ "$(dpkg-deb -f "$deb" Package)" == kworkspacerecall ]]
[[ "$(dpkg-deb -f "$deb" Version)" == "$(<VERSION)" ]]
dpkg-deb -e "$deb" "$root/control"
[[ "$(ls -1 "$root/control")" == $'control\nmd5sums' ]]
plugins=$(qtpaths6 --plugin-dir)
mkdir -p "$root$plugins/kwin/plugins" "$root/var/lib/dpkg"
touch "$root/var/lib/dpkg/status" "$root$plugins/kwin/plugins/peer.so"
# Unpack without configuration. The private root deliberately has no distribution dependency database.
fakeroot dpkg --root="$root" --log="$root/dpkg.log" --unpack "$deb"
fakeroot dpkg --root="$root" --log="$root/dpkg.log" --unpack "$deb"
(cd "$root" && md5sum --quiet -c control/md5sums)
test -f "$root$plugins/kwin/plugins/kworkspacerecall.so"
test -f "$root$plugins/plasma/kcms/systemsettings/kcm_kworkspacerecall.so"
test -x "$root/usr/bin/kworkspacerecall"
test -x "$root/usr/libexec/kworkspacerecall/kworkspacerecall-service"
test -f "$root/usr/libexec/kworkspacerecall/login_failures.py"
test -f "$root/usr/share/doc/kworkspacerecall/copyright"
test -f "$root/usr/lib/systemd/user/kworkspacerecall.service"
test ! -e "$root/usr/lib/systemd/user/plasma-kwin_wayland.service.d"
test ! -e "$root/usr/libexec/kworkspacerecall/kwin-plugin-path"
test ! -e "$root/etc"
fakeroot dpkg --root="$root" --log="$root/dpkg.log" --purge kworkspacerecall
test -f "$root$plugins/kwin/plugins/peer.so"
test "$(find "$root/usr" -type f -printf '%f\n')" == peer.so
echo 'Verified native layout, checksums, repeated unpack and isolated package removal.'
