# Settings, privacy and recovery

## What the controls do

The native KDE module has Restore and Review and diagnostics tabs. Each control has a keyboard label. The status line reports mode, protected source ID, last save, missing count and exclusions. Refresh updates the inventory after a change.

| Control | Effect |
| --- | --- |
| Automatically place reopened windows | Opt in for future startup observation windows. Disabled unless the helper has been explicitly armed |
| Maximum startup wait | Allow this much time from the first usable client. Complete matches can proceed after 750 ms of stability. Increase the limit for slow applications or monitors |
| Excluded application IDs | Omit all windows of each named application. Enter comma-separated desktop IDs |
| Title matching for | Opt in to matching normalized caption fingerprints for specified application IDs |
| Save layout now | Replace the protected source with the current complete layout. An explicitly empty workspace is allowed |
| Restore layout | Request a bounded one-time attempt. Closed, already handled or manually moved windows stay untouched |
| Pause placement | Cancel pending placement and disable automatic placement. Observation continues |
| Forget stored layouts | After confirmation, delete history, rotate the fingerprint salt and suspend recording |
| Resume capture | Restart observation after forgetting layouts. Placement stays disabled |
| Assign selected window | Confirm one ambiguous window and compatible destination. The helper rejects duplicate claims and incompatible apps |

A result of **tile assigned on inactive desktop** means KWin has registered the tile. Visit that desktop to apply the visible size, then use **Refresh** to check the result.

**A verified placement means the observed placement agrees with the assigned slot.** Only independent labels or the owner can confirm the identity. A client-constrained result means the compositor or application did not settle at the requested state. A missing count means fewer clients in an application group returned. KWorkspaceRecall never relaunches those applications.

## Privacy boundary

History lives in the kworkspacerecall subdirectory of the user's XDG state directory, normally ~/.local/state/kworkspacerecall/history.db. The directory must be private to the user and the database is created with mode 0600. The helper uses a restrictive umask. Preferences normally live in ~/.config/KWorkspaceRecall/Service.conf. The local session bus carries identity and placement data. Other processes running as the same user are within this trust boundary.

No raw captions, screenshots, credentials, command lines or document contents are intentionally captured. Optional title digests use a local salt. Anyone with the salt and plausible titles may be able to compare guesses. The application role is supplied by the client and could contain identifying information. Desktop names, application IDs, frames and repeated fingerprints are sensitive. Private browsing is not reliably detectable. Exclude the entire application if this matters. Exclusions affect future capture. Use Forget to remove existing history.

Forget clears stored revisions and compacts SQLite. It preserves settings and creates no auxiliary layout files or project log files. It cannot erase system journals, filesystem snapshots or independent backups. Use only synthetic data for issue reports.

## Rollback

To deactivate the current account, use `/usr/bin/kworkspacerecall rollback` before removing the Debian package. It preserves layout data and automatic placement preferences. Other placement engines keep their current settings. See [User test](UserTest.md) for details.

The test launcher uses a disposable home, display and bus. It removes its temporary profile on exit. The staged package has no active login hook. From a text console in the repository, run `scripts/uninstall.sh` if a local staging tree exists.

If a separately approved deployment is running, disable the helper's automatic setting from that user's session bus before any further testing.

```bash
qdbus6 org.kde.KWorkspaceRecall /KWorkspaceRecall org.kde.KWorkspaceRecall1.Pause
```

If necessary, stop the separately launched kworkspacerecall-service. Its absence prevents new placement decisions. Do not kill or replace KWin in a working session. Disable the kworkspacerecallEnabled entry in the Plugins group of the test profile's kwinrc before the next login. Remove any test-only plugin path and helper launch entry. Restore the prior Remember Window Positions state only after KWorkspaceRecall is inactive. No existing script state is modified by this repository's staged install or lab.
