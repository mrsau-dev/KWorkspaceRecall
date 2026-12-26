# KWorkspaceRecall

Remember where your windows belong on KDE Plasma Wayland. KWorkspaceRecall saves your layout when you log out, restart or shut down. At the next login it returns reopened windows to their desktops, screens and tiles.

**[v0.0.2](VERSION) · Kubuntu 26.04 · KWin Wayland 6.6.7 · x86-64**

[Install](#install) · [First use](#first-use) · [Settings](docs/Controls.md) · [Uninstall](#uninstall) · [Test results](docs/Testing.md) · [Changes](CHANGELOG.md)

## Install

**Install or update to the latest stable version.** Open **Konsole** as your normal desktop user. Review the [installer](install.sh) and [build steps](upgrade.sh) before running downloaded code. Paste this line with **Ctrl+Shift+V**.

```bash
curl -fsSL https://raw.githubusercontent.com/mrsau-dev/KWorkspaceRecall/main/install.sh | bash
```

1. The installer uses Python 3 to find the highest stable `vX.Y.Z` tag on GitHub. It prints the selected version and downloads that tag's source. Preview tags such as `v1.0.0-rc.1` are ignored.
2. Confirm any missing Ubuntu tools you want APT to install. The installer downloads matching KWin headers, checks the private headers against a pinned SHA-256 digest and builds a local Debian package.
3. Wait for the tests on a temporary desktop. Review APT's package list and approve the KWorkspaceRecall installation. Your desktop password goes into the terminal prompt only.
4. Save your work and sign out and back in when convenient. The installer enables this account without restarting KWin or signing you out.

Run the same command again when you want an update. It also works for reinstalling. If you used a development package numbered 0.2.0, 0.2.1 or 0.3.0, APT labels this release reset a downgrade. Your saved layouts and choices stay in place. Other newer versions are refused.

To **build and test without installing**, append `-s -- --check` after `bash`. To [choose a specific version](docs/UserTest.md#choose-a-version), append `-s -- --version 0.0.2` instead. You can combine both options.

## First use

1. Open **KWorkspaceRecall** from the application menu. In **Session**, automatic saving and placement are on by default.
2. Arrange a few windows. In **Apps**, check any apps you want KWorkspaceRecall to start if Plasma skips them. Choose **Apply**. The list starts unchecked.
3. Save your work, leave the windows open and log out normally. Sign in again.
4. Check **Windows** for restoration results. Visit each virtual desktop to see its tiles at their final size. Where two windows are indistinguishable, select the row marked **Needs review** and confirm the correct destination.

**When Plasma skips an app**, KWorkspaceRecall checks your approvals about 12 seconds into login. A saved app needs a unique installed graphical launcher and must still be missing. KWorkspaceRecall requests one launch without document arguments. Each app controls which projects, tabs or files it opens.

**When a launch fails**, KWorkspaceRecall can retry a confirmed early failure once. This separate option is on by default under **Session → Retry apps that fail to start at login**.

**For several windows of the same app**, use **Privacy → Use title matching for** to opt in by app ID. Save a new layout after applying this change. A unique project name can help distinguish windows even when a document changes. [Read about fingerprint privacy](docs/Controls.md#privacy-boundary).

**To revisit an earlier layout**, open **History**, select a save and review its apps and desktops. Confirm **Restore selected layout** to move matching open windows, including ones you moved manually. This keeps the latest save and starts no apps. The next normal logout still saves the current arrangement.

**Save now** and **Restore now** are optional. Normal changes stay in memory until the session ends. Cancelling logout preserves the previous layout. An incomplete or empty capture also retains it. Sudden power loss can lose recent changes.

## Uninstall

To stop using KWorkspaceRecall on this account only, run `kworkspacerecall disable`. To remove the Debian package for **all users**, first disable any other participating accounts. Then run the following as your normal desktop user.

```bash
kworkspacerecall uninstall
```

Review the removal plan and confirm. Saved layouts and preferences remain private to each account. Sign out and back in when ready to unload the current plugin. Use **Privacy → Forget layouts** before removal if you also want to delete this account's history.

## Troubleshooting

| Symptom | What to check |
| --- | --- |
| A window never opens | Check **Apps**, **Session → Restore windows at login** and **Privacy** exclusions. A missing or ambiguous launcher prevents startup. |
| The app opens in the wrong place | Open **Windows**, refresh, check for missing displays and review ambiguous matches. |
| Placement is blocked | Check for another placement script. The installer leaves other providers alone. |
| Missing `curl` | Install it with `sudo apt install curl`. |
| GitHub API unavailable | The installer tries public Git tags over HTTPS. If Git is missing, retry later or [choose an exact version](docs/UserTest.md#choose-a-version). |
| Matching KWin files unavailable | Check the installed version and run `sudo apt update`. Do not mix KWin versions. |
| Custom account files detected | Review [migration and recovery](docs/Discovery.md). The installer preserves custom edits. |

## Build from source

From a downloaded release, run `./upgrade.sh --check` to build and test without installing software. See [development notes](docs/Development.md) for prerequisites and the manual build. The installer uses the same test and package scripts.

## How placement works

1. The user service opens its private SQLite history and protects the last promoted layout.
2. The plugin enumerates windows on all desktops. It keeps a normal frame for each window through fullscreen changes. It never toggles fullscreen or asks KTileLock to change modes.
3. The helper uses application identity, role, distinct instance names and optional title fingerprints. Application-only matching requires exactly one saved window and no competing live window.
4. Uncertain pairs stay in place. Moving a window manually vetoes automatic placement. The review control supports an explicit assignment.
5. The plugin makes one automatic attempt per window. KWin registers tiles on the destination desktop. The helper checks the visible edges after each desktop becomes active. Check the document yourself if several windows look alike.

For an unambiguous single window going to another desktop, KWin can apply a preapproved destination as the window arrives. Windows that appear before the helper is ready, need title matching or depend on a late monitor use the usual checks. These clients can briefly appear on the current desktop. The normal early checks require 150 ms of stability for one window or 750 ms for a complete group.

The **maximum startup wait** defaults to 15 seconds, adjustable from 0.5 to 60 seconds. Leave it long enough for slow apps and monitors to appear. Ready apps can move during that time. Title matching remains off by default. Multiple otherwise identical windows can remain ambiguous.

**Saving happens when leaving the session.** Ordinary changes stay in memory. Cancelling logout restores the previous saved layout. An empty or incomplete exit inventory keeps that layout too. **Save now** is useful before a risky operation. Sudden power loss or a missing session notification can leave the last saved layout unchanged.

## Where to look

| Question | Start here |
| --- | --- |
| Why guard both fullscreen states? | [Capture and geometry](src/core/Layout.cpp) |
| How does the engine avoid swaps? | [Matcher](src/core/Matcher.cpp) |
| Which code can move a window? | [KWin adapter](src/kwin/Placement.cpp) |
| What happens during login or logout? | [Helper](src/service/Coordinator.cpp) and [decisions](docs/Architecture.md) |
| How do local KWin plugins coexist? | [Native plugin directories and account migration](docs/Discovery.md) |
| How are revisions protected? | [SQLite history](src/storage/History.cpp) |
| What can I configure? | [Settings, privacy and recovery](docs/Controls.md) |
| Which tests were run? | [Results and manual checks](docs/Testing.md) |

Known limits include real Plasma shutdown timing, physical display changes, KTileLock confined fullscreen, and real login performance. KWorkspaceRecall does not restore process memory, unsaved buffers, tabs or terminal commands. See the [deferred ideas](TODO.md).

## License

KWorkspaceRecall is licensed under [GNU GPL version 2](LICENSE) or, at your option, any later version (SPDX `GPL-2.0-or-later`). External dependencies retain their respective licenses.
