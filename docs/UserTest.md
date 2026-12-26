# Installing KWorkspaceRecall on Plasma Wayland

## Install the package

For a fresh download or an update use the [one-line installer](../README.md#install). Running it again picks up the newest stable tag. Updates happen only when you run the command.

### Choose a version

Use the same URL to check the latest stable version without installing it.

```bash
curl -fsSL https://raw.githubusercontent.com/mrsau-dev/KWorkspaceRecall/main/install.sh | bash -s -- --check
```

To install an exact release, add `--version`. Both `0.0.2` and `v0.0.2` select the same tag. This skips the GitHub tag lookup, which is useful if the public API rate limit is reached. The package's downgrade checks still apply.

```bash
curl -fsSL https://raw.githubusercontent.com/mrsau-dev/KWorkspaceRecall/main/install.sh | bash -s -- --version 0.0.2
```

### Use a local build

Use the local Debian package built for this KWin version. From the source checkout after [building](Development.md), install the package once for the computer.

```bash
sudo apt install "./builddir/kworkspacerecall_$(cat VERSION)_$(dpkg --print-architecture).deb"
```

## Activate once

Open **KWorkspaceRecall** from the application launcher on Plasma Wayland. On a new account, choose **Enable for this account**, confirm and sign out and back in when convenient. This lets KWin load the bridge. The equivalent terminal command is `/usr/bin/kworkspacerecall enable`. The Debian installation leaves other accounts inactive.

Already using the Debian package? Upgrade it normally. If settings report an older helper, the new behavior starts at the next login. Explicitly disabled options stay disabled. A previous 0.1.x account needs `/usr/bin/kworkspacerecall migrate` instead. [Migration](Discovery.md) checks known release files, preserves custom edits and retains user data.

## Use automatic saving and restore

1. Open **Session**. **Save layout on logout or shutdown** and **Restore windows at login** are checked by default. Use **Apply** after changing them. No test command is required.
2. Arrange open windows. Start with one per application so each has a unique match. Keep those windows open and save any work inside them.
3. Log out, restart or shut down normally from Plasma. The helper saves the first complete, nonempty layout when KWin signals session end. Cancelling logout keeps the previous saved layout.
4. Sign in to Plasma Wayland. Watch a single-window app saved on another desktop. It can start there immediately when KWin has its destination ready. Missing windows or screens may take the full wait, normally 15 seconds.
5. Visit each desktop to check tile sizes. Open **Windows** and choose **Refresh** to see the results. Select **Needs review** rows to assign ambiguous windows. Optional title matching has [privacy implications](Controls.md).

To test app startup, select a saved app in **Apps** and choose **Apply**. If Plasma skips that app, allow about 12 seconds for a launch request. To test history without another logout, use **Save now**, rearrange the same windows, save again and restore the older row in **History**. Check the resulting window positions and confirm the newer row is still available.

KWorkspaceRecall can separately retry an early failed launch for a saved app. It leaves Plasma's session preferences unchanged. It blocks placement if it detects Remember Window Positions or cannot check its status. Resolve that conflict before relying on automatic placement. The legacy `start-test` command explicitly changes the previous script preference and is unnecessary for normal operation.

## Remove or recover

Run `kworkspacerecall disable` to deactivate only this account. Use `kworkspacerecall uninstall` to deactivate this account and remove the system package after confirmation. The following separate steps remain available.

Run `/usr/bin/kworkspacerecall rollback` as each participating desktop user before removing the package. This stops that account's helper and removes its KWorkspaceRecall activation link, startup key, gate and managed compatibility links. The current KWin process can keep the bridge mapped until logout. Preferences, private history, shortcuts and other placement engines keep their settings.

To remove the system files after deactivation, run `sudo apt remove kworkspacerecall`. Package management does not edit home directories. If the package was removed first, reinstall it to run account rollback. The separately staged checkout under `local/` has its own removal command, `scripts/uninstall.sh`.
