# Native plugin discovery

The Debian package uses [Qt's installed plugin directory](https://doc.qt.io/qt-6/deployment-plugins.html). Run `qtpaths6 --plugin-dir` to see the distribution's path. On this amd64 build it is `/usr/lib/x86_64-linux-gnu/qt6/plugins`.

| Component | Package location |
| --- | --- |
| KWin bridge | `kwin/plugins/kworkspacerecall.so` under Qt's plugin directory |
| Settings module | `plasma/kcms/systemsettings/kcm_kworkspacerecall.so` under the same directory |
| Command and desktop action | `/usr/bin/kworkspacerecall` and `/usr/share/applications/org.kde.KWorkspaceRecall.desktop` |
| User unit | `/usr/lib/systemd/user/kworkspacerecall.service` |
| Helper, account manager and gate template | `/usr/libexec/kworkspacerecall/` |

The KWin bridge and settings panel no longer depend on `QT_PLUGIN_PATH`. An unrelated value can replace that variable without removing Qt's compiled-in plugin directory. The package does not set, clear or append to it. The launcher directly starts `kcmshell6 kcm_kworkspacerecall`. Duplicate plugin IDs or incompatible KWin ABIs remain separate problems.

## Account boundary

The package installs a disabled-by-default KWin plugin. It has no maintainer scripts that change home directories or start a service. Each participating account keeps one short drop-in at `~/.config/systemd/user/plasma-kwin_wayland.service.d/kworkspacerecall.conf`.

```ini
[Service]
Environment=KWORKSPACERECALL_ARMED=1
```

This gate retains the compositor-side safety check. The helper unit sets its own gate. Saving on exit and placement at login default to on for activated accounts. The helper respects explicit opt-outs and checks for a competing placement script. There are no discovery commands, temporary environment files or changes to KWin's start command.

## Migration and recovery

After installing the package, use the full command `/usr/bin/kworkspacerecall migrate` to bypass the old launcher. The manager checks package status, KWin version, expected modules and the account's existing files before retiring the old installation.

- **0.1.2** requires an intact installation manifest, matching release fingerprints and a recognized service link. The migration retires the path helper and private modules, replaces the user service with the packaged unit and keeps the original launcher path as a link.
- **0.1.1** has no manifest. Its service, static drop-in, launcher, desktop entry and binaries must match the known release and unchanged engines.
- **0.1.0** requires an inactive old bridge. The manager stops the old helper, moves the complete configuration and database directories including SQLite journals, and activates the renamed service.
- **Repeated activation** verifies the existing gate and reloads the manager. It leaves manually disabled services and plugin opt-ins alone.

For 0.1.1 and 0.1.2, migration changes the service link only when it was enabled. A manager reload selects the packaged unit without replacing either running process. Existing executable mappings can refer to retired files until the next login. On handled failures the account manager reverses recorded changes. An unrecognized configuration is left for review. The system package and per-account activation are independent, so a failed migration leaves the package installed.

## After the next normal login

```bash
qdbus6 org.kde.KWin /Plugins org.kde.KWin.Plugins.LoadedPlugins
systemctl --user show kworkspacerecall.service -p FragmentPath
kworkspacerecall status
```

Look for `kworkspacerecall`, the packaged unit path and a ready bridge. The [test harness](Testing.md) also checks the mapped module files in private processes. See [account removal](UserTest.md#remove-or-recover) before uninstalling the Debian package.
