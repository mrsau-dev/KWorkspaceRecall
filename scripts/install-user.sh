#!/bin/bash
# Install the tested 6.6.7 binaries for this user only. Refuse collisions and unknown prior settings.
# The compositor is never restarted or hot patched. Recording begins after the next Wayland login.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
base="$HOME/.local/lib/kworkspacerecall"
units="$HOME/.config/systemd/user"
dropin="$units/plasma-kwin_wayland.service.d/kworkspacerecall.conf"
launcher="$HOME/.local/bin/kworkspacerecall"
app="$HOME/.local/share/applications/org.kde.KWorkspaceRecall.desktop"
[[ "$(dpkg-query -W -f='${Version}' kwin-wayland)" == 4:6.6.7-* && "$XDG_SESSION_TYPE" == wayland ]]
for path in "$base" "$dropin" "$launcher" "$app" "$units/kworkspacerecall.service" \
    "$HOME/.config/KWorkspaceRecall/Service.conf" "$HOME/.local/state/kworkspacerecall/history.db"; do
    if [[ -e "$path" || -L "$path" ]]; then echo "Already exists: $path" >&2; exit 2; fi
done
# Read only the two relevant values. No copies of private KWin configuration are kept.
read_plugin() {
    QT_QPA_PLATFORM=offscreen kreadconfig6 --file kwinrc --group Plugins --key "$1" --default absent
}
[[ "$(read_plugin kworkspacerecallEnabled)" == absent ]]
previous=$(read_plugin rememberwindowpositionsEnabled)
[[ "$previous" == true || "$previous" == false ]]
[[ -z "$(systemctl --user show-environment | grep '^QT_PLUGIN_PATH=.' || true)" ]]
# A migration stages the new program files first, before the old helper stops.
if [[ "${1:-}" != --prepare-upgrade ]]; then
    [[ -z "$(systemctl --user show plasma-kwin_wayland.service -p Environment --value | grep QT_PLUGIN_PATH || true)" ]]
    [[ ! -e "$HOME/.config/systemd/user/workspace-restore.service" ]] || {
        echo 'Existing Workspace Restore installation. Use scripts/migrate-user.sh.' >&2
        exit 2
    }
fi
for item in builddir/{kworkspacerecall-service,kwin/plugins/kworkspacerecall.so,plasma/kcms/systemsettings/kcm_kworkspacerecall.so}; do
    [[ -f "$item" ]]
    if ldd "$item" | grep -q 'not found'; then echo "Missing library for $item" >&2; exit 3; fi
done
install -Dm700 builddir/kworkspacerecall-service "$base/kworkspacerecall-service"
install -Dm600 builddir/kwin/plugins/kworkspacerecall.so "$base/plugins/kwin/plugins/kworkspacerecall.so"
install -Dm600 builddir/plasma/kcms/systemsettings/kcm_kworkspacerecall.so "$base/plugins/plasma/kcms/systemsettings/kcm_kworkspacerecall.so"
printf '%s\n' "$previous" > "$base/previous-script"
install -Dm700 scripts/kworkspacerecall "$launcher"
install -Dm600 packaging/kworkspacerecall.service "$units/kworkspacerecall.service"
install -Dm600 packaging/kworkspacerecall.conf "$dropin"
mkdir -p "$HOME/.local/share/applications"
sed "s|^Exec=.*|Exec=\"$launcher\" settings|" packaging/org.kde.KWorkspaceRecall.desktop > "$app"
printf 'Actions=Test;\n\n[Desktop Action Test]\nName=Start restore test at next login\nExec="%s" gui-test\n' "$launcher" >> "$app"
desktop-file-validate "$app"
if [[ "${1:-}" == --prepare-upgrade ]]; then exit 0; fi
QT_QPA_PLATFORM=offscreen kwriteconfig6 --file kwinrc --group Plugins --key kworkspacerecallEnabled --type bool true
systemctl --user daemon-reload
systemctl --user enable --now kworkspacerecall.service
systemctl --user is-active kworkspacerecall.service
"$launcher" status
