# Settings, privacy and recovery

## What the controls do

Open **KWorkspaceRecall** from the launcher or System Settings. **Enable for this account** activates a new Wayland account after confirmation. **Refresh** updates live results. **Apply** saves preference edits. The status under the title reflects the running helper, which can still be using an older version until the next login.

| Tab | Control | Effect |
| --- | --- | --- |
| Session | Save layout on logout or shutdown | On by default. Save a complete nonempty layout once as Plasma ends the session. Ordinary edits remain in memory |
| Session | Restore windows at login | On by default. Place windows after Plasma or an application reopens them. Previously disabled settings stay off |
| Session | Retry apps that fail to start at login | On by default with automatic placement. Retry a confirmed early launch failure once through KDE if the saved app never appeared |
| Session | Maximum wait | Allow 0.5 to 60 seconds for late windows and monitors. The default is 15 seconds. Eligible windows move immediately. Normal early checks wait 150 ms for a single window or 750 ms for a complete group |
| Session | Saved layout | Show the number of eligible saved windows and the local save time |
| Session | Save now | Immediately replace the login layout with the current complete arrangement. The panel requires a nonempty inventory |
| Session | Restore now | Request a single attempt. Closed, already handled and manually moved windows stay untouched |
| Windows | Pause placement | Stop pending placement and turn off automatic placement. The exit save preference stays unchanged |
| Windows | Assign window | Select a row marked Needs review, choose an unclaimed same-app destination and confirm the move |
| Apps | Open missing apps at login | Approve specific apps from your current or saved windows. Disabled by default. Choose Apply to save the list |
| History | Restore selected layout | Browse up to twenty saves by local time and revision number. Review app IDs and desktops. Confirm to move open matches, including previously moved windows |
| Privacy | Exclude applications | Skip all windows of each named application. Use comma-separated application IDs from Windows |
| Privacy | Use title matching for | Store salted fingerprints of normalized captions and their components for the named applications. Off by default |
| Privacy | Forget layouts | Confirm deletion of all history, rotation of the fingerprint salt and suspension of recording and automatic placement |
| Privacy | Resume recording | Resume observation after forgetting. Automatic placement stays off until re-enabled |

**Defaults** stages automatic saving, placement and launch retry, resets the wait and clears missing-app approvals and title matching permissions. It retains exclusions and never resumes suspended recording. **Apply** the staged changes before leaving. The helper reads `SaveOnExit` and `Automatic` independently. Turning off exit saving keeps the current saved layout available for future logins.

If you cancel logout, the previous layout stays available. A forced power-off or a missing KWin session signal can lose changes since the last save. Use **Save now** for an extra manual checkpoint.

A result of **Tiled on another desktop** means KWin has registered the tile. Visit that desktop to apply the visible size, then use **Refresh** to check the result.

**A verified placement means the observed placement agrees with the assigned slot.** Only independent labels or the owner can confirm the identity. A client-constrained result means the compositor or application did not settle at the requested state. A missing count means fewer clients in an application group returned. Only approved saved apps qualify for a missing launch. A confirmed [failed launch](Architecture.md#decision-7--retry-only-a-confirmed-login-launch-failure) uses the independent retry preference.

## Apps and history

In **Apps**, tick the application IDs you want to open if Plasma skips them. Each needs a unique installed graphical desktop entry. Automatic placement must be enabled. About 12 seconds into a new login, the helper checks the current Plasma restore session and application units. If it cannot verify the login, it skips the launch. Apps already observed, even if you closed them, stay closed. One request can reopen several windows when the application manages its own session.

In **History**, select a row to see its destinations. The list includes manual and session-end saves. Identical consecutive saves can share a row. **Restore selected layout** stops outstanding login work and moves only compatible open windows. It can replace an earlier manual move. Closed apps, ambiguous matches, excluded apps and fullscreen windows stay untouched. Later user intervention cancels a pending move. Selecting a row leaves the saved login layout intact. The normal save-on-exit preference still applies.

## Privacy boundary

History lives in the kworkspacerecall subdirectory of the user's XDG state directory, normally ~/.local/state/kworkspacerecall/history.db. The directory must be private to the user and the database is created with mode 0600. The helper uses a restrictive umask. Preferences normally live in ~/.config/KWorkspaceRecall/Service.conf. The local session bus carries identity and placement data. Other processes running as the same user are within this trust boundary.

No raw captions, screenshots, credentials, command lines or document contents are intentionally captured. Distinct application instance names and optional title components use a local salt. Shared components cannot distinguish two windows. Enabling title matching is most useful when a unique project stays in the title while the document changes. Apply it before saving the layout. Anyone with the salt and plausible titles may be able to compare guesses. The application role is supplied by the client and could contain identifying information. Desktop names, application IDs, frames and repeated fingerprints are sensitive. Private browsing is not reliably detectable. Exclude the entire application if this matters. Exclusions affect future capture. Use Forget to remove existing history.

Forget clears stored revisions and compacts SQLite. It preserves settings and creates no auxiliary layout files or project log files. It cannot erase system journals, filesystem snapshots or independent backups. Use only synthetic data for issue reports.

## Rollback

To deactivate the current account, use `/usr/bin/kworkspacerecall rollback` before removing the Debian package. It preserves layout data and automatic placement preferences. Other placement engines keep their current settings. See [User test](UserTest.md) for details.

The test launcher uses a disposable home, display and bus. It removes its temporary profile on exit. The staged package has no active login hook. From a text console in the repository, run `scripts/uninstall.sh` if a local staging tree exists.

If a separately approved deployment is running, disable the helper's automatic setting from that user's session bus before any further testing.

```bash
qdbus6 org.kde.KWorkspaceRecall /KWorkspaceRecall org.kde.KWorkspaceRecall1.Pause
```

If necessary, stop the separately launched kworkspacerecall-service. Its absence prevents new placement decisions. Do not kill or replace KWin in a working session. Disable the kworkspacerecallEnabled entry in the Plugins group of the test profile's kwinrc before the next login. Remove any test-only plugin path and helper launch entry. Restore the prior Remember Window Positions state only after KWorkspaceRecall is inactive. No existing script state is modified by this repository's staged install or lab.
