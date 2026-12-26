# Trying KWorkspaceRecall on Plasma Wayland

Run `scripts/install-user.sh` from a tested build as the desktop user. A fresh installation starts the helper in observation mode and leaves the previous placement script as configured. A user service drop-in adds the private Qt plugin directory to KWin when it next starts.

### Updating KWorkspaceRecall

Run the same installer to upgrade the original 0.1.1 configuration or refresh 0.1.2. It checks the installed files, updates [plugin discovery](Discovery.md) and reloads the user service manager. Existing preferences, automatic placement, history and shortcuts stay as configured. If the installer reports a custom file, review the edit before retrying. A normal Plasma Wayland sign-in will pick up the new path. **Skip the first-test steps when updating discovery.** The test action changes placement preferences.

### Upgrading the previous name

For a 0.1.0 Workspace Restore installation with its helper running and its bridge still inactive, use `scripts/migrate-user.sh` after building instead of the fresh installer. It moves preferences and history into the new directories and forwards `~/.local/bin/workspace-restore` to `~/.local/bin/kworkspacerecall`. If the old bridge is already running, the script refuses a live switch. A completed upgrade needs no second installation.

### First test

1. **Sign out and back in once.** Save work first. KWin loads the observer on the new login. Until then the settings panel can say “Waiting for KWin”.
2. Search for **KWorkspaceRecall** in the application launcher. Open **Review and diagnostics** and refresh. Check that ordinary windows appear. Start with one window per application. For multiple windows of the same application, optionally set approved desktop IDs under **Title matching for**, apply and refresh. Review the [privacy limitations](Controls.md) first.
3. Arrange a few recognizable windows on different desktops. Leave fullscreen before the first test. From a terminal run `~/.local/bin/kworkspacerecall start-test`. Alternatively use the launcher's **Start restore test at next login** action. The command refuses an incomplete or empty inventory. It saves the arrangement, sets automatic placement on and disables Remember Window Positions for the next login. It does not log you out. Avoid changing the arrangement again before signing out.
4. **Sign out and back in again.** Let KDE reopen the applications and allow the configured startup interval, normally 15 seconds. Review desktop membership, frame edges and any skipped windows. Verify identities yourself. The helper blocks placement if it still detects the competing script.

Use `~/.local/bin/kworkspacerecall status` for a summary without titles. **Pause placement** stops new placement requests. Do not manually enable both engines. The automatic checkbox alone does not switch the previous script off.

## Remove or recover

Run `~/.local/bin/kworkspacerecall rollback` as the same user from a terminal or a text console. After checking the installation, it stops the helper and removes KWorkspaceRecall's program files, launcher, service, drop-in and startup key. The running compositor continues until the end of the session. If you want to use Remember Window Positions again, enable it yourself once KWorkspaceRecall is inactive. Removal leaves that script's setting unchanged.

Preferences and private history are retained. If you want to delete layouts, use **Forget stored layouts** before rollback. Use the in-place update for a reinstall. A fresh install refuses to overwrite existing settings or data directories. The packaging rehearsal under `local/` is independent of this installation.
