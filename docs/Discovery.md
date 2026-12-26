# How KWin finds KWorkspaceRecall

The per-user installer owns one drop-in at `~/.config/systemd/user/plasma-kwin_wayland.service.d/kworkspacerecall.conf`. It keeps the existing `KWORKSPACERECALL_ARMED=1` gate and leaves the service's `ExecStart` intact. Automatic placement still requires the helper's existing opt-in and safety checks.

## Startup sequence

1. The drop-in declares `EnvironmentFile=-%t/kworkspacerecall-kwin.env`. Here `%t` is the user's runtime directory. The optional file supplies environment variables to this service alone.
2. An early `ExecCondition` removes KWorkspaceRecall's own stale file before any provider's pre-start commands run. Otherwise an old file ordered after another provider's file could mask that provider's newly computed path.
3. An `ExecStartPre` removes the same file immediately before the next `ExecStartPre` runs `%h/.local/lib/kworkspacerecall/kwin-plugin-path`. Systemd reads the environment files again for each command. A previous provider's contribution is now part of the helper's inherited `QT_PLUGIN_PATH`.
4. The helper keeps nonempty entries in order, drops existing copies of its own directory including trailing-slash variants, and appends `$HOME/.local/lib/kworkspacerecall/plugins` once. It rejects line breaks and requires an absolute home directory without a colon. It doubles backslashes and escapes double quotes inside one double-quoted assignment. A mode-0600 temporary file in the same directory is closed and atomically renamed into place. No shell interprets the value.
5. Later providers can extend this path in the same way. KWin inherits the final value. An `ExecStartPost` removes KWorkspaceRecall's file. All preparation and cleanup commands carry the systemd `-` prefix. A missing helper or failed write can lose this plugin for a login while still allowing KWin to start.

Each cooperating provider owns its own file and declares its file and preparation commands together. An independent provider that replaces the entire value later can still discard earlier entries. KWorkspaceRecall neither reads peer files nor changes the manager environment. The settings launcher calls the same helper with `--settings` and passes the composed value directly to `kcmshell6` without a runtime file.

## Installation boundaries

The installer checks the Wayland session, matching KWin ABI and shared libraries. It discards the calling shell's Qt path locally before running installation tools. It never imports that path into systemd.

- **0.1.1 refresh.** The static drop-in and command must match the previous release fingerprints. The user service, desktop entry and three installed binaries must match the package and build. The refresh installs the new hook, launcher, installer and inventory. It only requests a user-manager reload.
- **Subsequent refresh.** The installer checks the fixed list of owned files against `~/.local/lib/kworkspacerecall/installed.json`. Edited files stop the update before service changes. Neither manifest data nor the combined service environment can add paths to the removal list.
- **0.1.0 migration.** The older release's known unit, drop-in, command and desktop entry identify the installation. Migration requires its helper running and its bridge inactive. After stopping that helper, the installer moves the preferences directory and the entire SQLite directory, including any journals, then enables and checks the renamed service. The old command forwards to the new launcher.
- **Recovery.** For handled errors the installer unwinds recorded operations in reverse order, restoring changed files and keys, moved directories and prior service activity as applicable. An interrupted power supply or an unavailable user manager can still require manual recovery. See [removal](UserTest.md#remove-or-recover) for the separate, explicit rollback action.

## Checking a login

A manager reload makes the drop-in available for the next launch. An already-running KWin keeps the environment it started with. After a normal Wayland login, check the compositor's loaded plugins and the helper's aggregate status.

```bash
qdbus6 org.kde.KWin /Plugins org.kde.KWin.Plugins.LoadedPlugins
~/.local/bin/kworkspacerecall status
```

Look for `kworkspacerecall` and the IDs of the other enabled plugins. The runtime file normally disappears after startup. A static `systemctl show` of `Environment` cannot confirm the path seen by the launched process. The [disposable service test](Testing.md) captures that value directly.
