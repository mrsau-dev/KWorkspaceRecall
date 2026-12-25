# Trying KWorkspaceRecall on Plasma Wayland

The per-user installer runs once from a tested build with `scripts/install-user.sh`. If already installed, start at step 1. No sudo or system-wide installation is needed. The helper starts immediately. A user service override adds the private Qt plugin directory to KWin at its next start. The installed module defaults to observation and leaves the previous placement script enabled.

### Upgrading the previous name

For a 0.1.0 Workspace Restore installation with its helper running and its bridge still inactive, use `scripts/migrate-user.sh` after building instead of the fresh installer. It moves preferences and history into the new directories and forwards `~/.local/bin/workspace-restore` to `~/.local/bin/kworkspacerecall`. If the old bridge is already running, the script refuses a live switch. A completed upgrade needs no second installation.

### First test

1. **Sign out and back in once.** Save work first. KWin loads the observer on the new login. Until then the settings panel can say “Waiting for KWin”.
2. Search for **KWorkspaceRecall** in the application launcher. Open **Review and diagnostics** and refresh. Check that ordinary windows appear. Start with one window per application. For multiple windows of the same application, optionally set approved desktop IDs under **Title matching for**, apply and refresh. Review the [privacy limitations](Controls.md) first.
3. Arrange a few recognizable windows on different desktops. Leave fullscreen before the first test. From a terminal run `~/.local/bin/kworkspacerecall start-test`. Alternatively use the launcher's **Start restore test at next login** action. The command refuses an incomplete or empty inventory. It saves the arrangement, sets automatic placement on and disables Remember Window Positions for the next login. It does not log you out. Avoid changing the arrangement again before signing out.
4. **Sign out and back in again.** Let KDE reopen the applications and allow the configured startup interval, normally 15 seconds. Review desktop membership, frame edges and any skipped windows. Verify identities yourself. The helper blocks placement if it still detects the competing script.

Use `~/.local/bin/kworkspacerecall status` for a summary without titles. **Pause placement** stops new placement requests. Do not manually enable both engines. The automatic checkbox alone does not switch the previous script off.

## Remove or recover

Run `~/.local/bin/kworkspacerecall rollback` as the same user from a terminal or a text console. It stops the helper, removes the installed files, launcher and service override, and restores the prior script setting if the test switch was used. It does not terminate KWin. The next sign-in picks up the original plugin configuration.

Preferences and private history are retained. If you want to delete layouts, use **Forget stored layouts** before rollback. The installer refuses to overwrite existing settings, data or an existing installation. The packaging rehearsal under local/ is independent of this install.
