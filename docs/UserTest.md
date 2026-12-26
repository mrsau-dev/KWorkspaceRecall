# Installing KWorkspaceRecall on Plasma Wayland

## Install the package

Use the local Debian package built for this KWin version. From the source checkout after [building](Development.md), install the package once for the computer.

```bash
sudo apt install "./builddir/kworkspacerecall_$(cat VERSION)_$(dpkg --print-architecture).deb"
```

Run **one** of the following as the desktop user, without sudo.

| Account | Command |
| --- | --- |
| New installation | `/usr/bin/kworkspacerecall enable` |
| Existing 0.1.x installation | `/usr/bin/kworkspacerecall migrate` |
| Already using the Debian package | Upgrade the package normally. Existing account settings continue to apply. |

The explicit path selects the packaged command even when an older user launcher is first in PATH. A fresh account starts the helper in observation mode. The KWin bridge is disabled by default for accounts that have not opted in.

## Upgrading an existing installation

The [migration](Discovery.md) checks the known release files and refuses custom edits. Versions 0.1.1 and 0.1.2 keep the running helper, enabled state, automatic placement preference, history and keyboard shortcuts. The previous Workspace Restore 0.1.0 rename requires its helper running and its bridge inactive. The original command remains available through a compatibility link.

Wait for a normal Wayland login for the packaged bridge to take over. Check `kworkspacerecall status` after login. **Skip the first-test steps for an upgrade.** The test action deliberately changes placement preferences.

## First test for a new account

1. **Sign out and back in once.** Save work first. KWin loads the observer on the new login. Until then the settings panel can say “Waiting for KWin”.
2. Search for **KWorkspaceRecall** in the application launcher. Open **Review and diagnostics** and refresh. Check that ordinary windows appear. Start with one window per application. For multiple windows of the same application, optionally set approved desktop IDs under **Title matching for**, apply and refresh. Review the [privacy limitations](Controls.md) first.
3. Arrange a few recognizable windows on different desktops. Leave fullscreen before the first test. From a terminal run `kworkspacerecall start-test`. Alternatively use the launcher's **Start restore test at next login** action. The command refuses an incomplete or empty inventory. It saves the arrangement, sets automatic placement on and disables Remember Window Positions for the next login. It does not log you out. Avoid changing the arrangement again before signing out.
4. **Sign out and back in again.** Let KDE reopen the applications. A complete layout can return early. Missing windows or displays can take the full configured interval, normally 15 seconds. Visit each desktop and switch back to check tile sizes. The helper blocks placement if it still detects the competing script.

Use `kworkspacerecall status` for a summary without titles. **Pause placement** stops new placement requests. Do not manually enable both engines. The automatic checkbox alone does not switch the previous script off.

## Remove or recover

Run `/usr/bin/kworkspacerecall rollback` as each participating desktop user before removing the package. This stops that account's helper and removes its KWorkspaceRecall activation link, startup key, gate and managed compatibility links. The current KWin process can keep the bridge mapped until logout. Preferences, private history, shortcuts and other placement engines keep their settings.

To remove the system files after deactivation, run `sudo apt remove kworkspacerecall`. Package management does not edit home directories. If the package was removed first, reinstall it to run account rollback. The separately staged checkout under `local/` has its own removal command, `scripts/uninstall.sh`.
