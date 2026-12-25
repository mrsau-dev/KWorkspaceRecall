#!/bin/bash
# Install the tested 6.6.7 binaries for this user only. Refuse collisions and unknown prior settings.
# The compositor is never restarted or hot patched. Recording begins after the next Wayland login.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
base="$HOME/.local/lib/workspace-restore"
units="$HOME/.config/systemd/user"
dropin="$units/plasma-kwin_wayland.service.d/workspace-restore.conf"
launcher="$HOME/.local/bin/workspace-restore"
app="$HOME/.local/share/applications/org.kde.WorkspaceRestore.desktop"
[[ "$(dpkg-query -W -f='${Version}' kwin-wayland)" == 4:6.6.7-* && "$XDG_SESSION_TYPE" == wayland ]]
for path in "$base" "$dropin" "$launcher" "$app" "$units/workspace-restore.service" \
    "$HOME/.config/WorkspaceRestore/Service.conf" "$HOME/.local/state/workspace-restore/history.db"; do
    if [[ -e "$path" || -L "$path" ]]; then echo "Already exists: $path" >&2; exit 2; fi
done
# Read only the two relevant values. No copies of private KWin configuration are kept.
read_plugin() {
    QT_QPA_PLATFORM=offscreen kreadconfig6 --file kwinrc --group Plugins --key "$1" --default absent
}
[[ "$(read_plugin workspacerestoreEnabled)" == absent ]]
previous=$(read_plugin rememberwindowpositionsEnabled)
[[ "$previous" == true || "$previous" == false ]]
[[ -z "$(systemctl --user show-environment | grep '^QT_PLUGIN_PATH=.' || true)" ]]
[[ -z "$(systemctl --user show plasma-kwin_wayland.service -p Environment --value | grep QT_PLUGIN_PATH || true)" ]]
for item in builddir/{workspace-restore-service,kwin/plugins/workspacerestore.so,plasma/kcms/systemsettings/kcm_workspacerestore.so}; do
    [[ -f "$item" ]]
    if ldd "$item" | grep -q 'not found'; then echo "Missing library for $item" >&2; exit 3; fi
done
install -Dm700 builddir/workspace-restore-service "$base/workspace-restore-service"
install -Dm600 builddir/kwin/plugins/workspacerestore.so "$base/plugins/kwin/plugins/workspacerestore.so"
install -Dm600 builddir/plasma/kcms/systemsettings/kcm_workspacerestore.so "$base/plugins/plasma/kcms/systemsettings/kcm_workspacerestore.so"
printf '%s\n' "$previous" > "$base/previous-script"
install -Dm700 scripts/workspace-restore "$launcher"
install -Dm600 packaging/workspace-restore.service "$units/workspace-restore.service"
install -Dm600 packaging/workspace-restore.conf "$dropin"
mkdir -p "$HOME/.local/share/applications"
sed "s|^Exec=.*|Exec=\"$launcher\" settings|" packaging/org.kde.WorkspaceRestore.desktop > "$app"
printf 'Actions=Test;\n\n[Desktop Action Test]\nName=Start restore test at next login\nExec="%s" gui-test\n' "$launcher" >> "$app"
desktop-file-validate "$app"
QT_QPA_PLATFORM=offscreen kwriteconfig6 --file kwinrc --group Plugins --key workspacerestoreEnabled --type bool true
systemctl --user daemon-reload
systemctl --user enable --now workspace-restore.service
systemctl --user is-active workspace-restore.service
"$launcher" status
