#!/bin/bash
# Upgrade the 0.1.0 per-user test installation to KWorkspaceRecall.
# Never restart KWin, change the competing script, or copy private layout data into the repository.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
units="$HOME/.config/systemd/user"
dropins="$units/plasma-kwin_wayland.service.d"
bin="$HOME/.local/bin"
lib="$HOME/.local/lib"
apps="$HOME/.local/share/applications"
state="$HOME/.local/state"
old=workspace-restore
new=kworkspacerecall
old_app="$apps/org.kde.WorkspaceRestore.desktop"
new_app="$apps/org.kde.KWorkspaceRecall.desktop"
old_config="$HOME/.config/WorkspaceRestore"
new_config="$HOME/.config/KWorkspaceRecall"
export QT_QPA_PLATFORM=offscreen

# Access only plugin keys, preserving unrelated KWin preferences.
plugin_value() {
    kreadconfig6 --file kwinrc --group Plugins --key "$1" --default absent
}
# Set or remove a single plugin startup key. No live compositor reload is requested.
plugin_write() {
    kwriteconfig6 --file kwinrc --group Plugins --key "$1" "$2"
}
# Refuse a live bridge or a mixed installation. Moving a live database requires stopping its owner first.
systemctl --user is-enabled --quiet "$old.service"
systemctl --user is-active --quiet "$old.service"
loaded=$(qdbus6 org.kde.KWin /Plugins org.kde.KWin.Plugins.LoadedPlugins)
if grep -qxE 'workspacerestore|kworkspacerecall' <<<"$loaded"; then
    echo "A bridge is already active. Do not migrate during an active restore session." >&2
    exit 2
fi
[[ "$(plugin_value workspacerestoreEnabled)" == true ]]
[[ "$(plugin_value kworkspacerecallEnabled)" == absent ]]
[[ "$(systemctl --user show plasma-kwin_wayland.service -p Environment --value)" == *"QT_PLUGIN_PATH=$lib/$old/plugins"* ]]
for path in "$lib/$old/previous-script" "$bin/$old" "$old_app" "$dropins/$old.conf" \
    "$units/$old.service" "$old_config/Service.conf" "$state/$old/history.db"; do
    [[ -f "$path" && ! -L "$path" ]] || { echo "Unexpected installation at $path" >&2; exit 2; }
done
for path in "$new_config" "$state/$new" "$lib/$new" "$bin/$new" "$new_app" \
    "$dropins/$new.conf" "$units/$new.service"; do
    [[ ! -e "$path" && ! -L "$path" ]] || { echo "Refusing to replace $path" >&2; exit 2; }
done
backup=$(mktemp -d "$lib/.workspace-restore-upgrade.XXXXXXXX")
# Restore the old service, key and data paths after an interrupted switch. Keep failed binaries for inspection.
recover() {
    trap - ERR INT TERM
    set +e
    systemctl --user disable --now "$new.service" 2>/dev/null
    if [[ -L "$bin/$old" && "$(readlink "$bin/$old")" == "$new" ]]; then unlink "$bin/$old"; fi
    for path in "$bin/$new" "$new_app" "$dropins/$new.conf" "$units/$new.service"; do
        if [[ -f "$path" ]]; then mv -- "$path" "$backup/failed-$(basename "$path")"; fi
    done
    if [[ -d "$lib/$new" ]]; then mv -- "$lib/$new" "$backup/failed-binaries"; fi
    if [[ -d "$new_config" && ! -e "$old_config" ]]; then mv -- "$new_config" "$old_config"; fi
    if [[ -d "$state/$new" && ! -e "$state/$old" ]]; then mv -- "$state/$new" "$state/$old"; fi
    for path in "$bin/$old" "$old_app" "$dropins/$old.conf" "$units/$old.service"; do
        if [[ -f "$backup/$(basename "$path")" ]]; then mv -- "$backup/$(basename "$path")" "$path"; fi
    done
    plugin_write kworkspacerecallEnabled --delete
    plugin_write workspacerestoreEnabled true
    systemctl --user daemon-reload
    systemctl --user enable --now "$old.service"
    echo "Upgrade interrupted. Check the original service and $backup" >&2
    exit 1
}
trap recover ERR INT TERM
scripts/install-user.sh --prepare-upgrade
cp -- "$lib/$old/previous-script" "$lib/$new/previous-script"
if [[ -f "$lib/$old/switched" ]]; then touch "$lib/$new/switched"; fi
systemctl --user disable --now "$old.service"
# Move the entire state directory to keep SQLite journal files adjacent to their database.
mv -- "$old_config" "$new_config"
mv -- "$state/$old" "$state/$new"
for path in "$bin/$old" "$old_app" "$dropins/$old.conf" "$units/$old.service"; do
    mv -- "$path" "$backup/"
done
ln -s "$new" "$bin/$old"
plugin_write kworkspacerecallEnabled true
plugin_write workspacerestoreEnabled --delete
systemctl --user daemon-reload
systemctl --user enable --now "$new.service"
systemctl --user is-active --quiet "$new.service"
qdbus6 org.kde.KWorkspaceRecall /KWorkspaceRecall org.kde.KWorkspaceRecall1.Status |
    python3 -c 'import json,sys; sys.exit(int(json.load(sys.stdin)["error"]))'
[[ "$(plugin_value kworkspacerecallEnabled)" == true ]]
[[ "$(plugin_value workspacerestoreEnabled)" == absent ]]
trap - ERR INT TERM
# Retire the exact old binaries and inactive launch files. Never remove private settings or unknown files.
rm -f -- "$backup/$old" "$backup/org.kde.WorkspaceRestore.desktop" "$backup/$old.conf" "$backup/$old.service"
rmdir "$backup"
rm -f -- "$lib/$old/previous-script" "$lib/$old/switched" "$lib/$old/workspace-restore-service" \
    "$lib/$old/plugins/kwin/plugins/workspacerestore.so" \
    "$lib/$old/plugins/plasma/kcms/systemsettings/kcm_workspacerestore.so"
find "$lib/$old" -depth -type d -empty -delete
"$bin/$new" status
