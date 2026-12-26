# Changelog

## 0.0.2 — Placement, identification, app startup and layout history

- Place eligible single-window apps on their saved desktops during KWin's window-added callback. Keep the normal checks for uncertain matches.
- Distinguish application instances and, with title matching enabled, use unique title components across changing documents. Earlier layouts remain readable.
- Choose saved apps in **Apps** to start once when Plasma skips them. No apps are approved by default. The retry setting for failed launches remains independent.
- Browse up to twenty recent saves in **History**. Restore a selected arrangement to matching open windows without overwriting the latest save.

## 0.0.1 — Faster placement at login

- Install or update from one permanent URL. Select the highest stable version tag automatically, or use `--version` to choose a specific release. Keep `--check` for a test build without installation.
- Restore each application independently. A missing application no longer delays every other window.
- Check single-window matches after 150 ms. Keep the 750 ms check for groups of windows from the same application and the configured maximum wait for late arrivals.
- Reserve destinations once KWin acknowledges placement. A window opened after its predecessor closes cannot take the same slot again during startup.
- Measure desktop changes directly in virtual KWin with staggered application launches and a missing saved app.

## 0.0.0 — First public release

- Reset version numbering for the public repository. Earlier development builds are listed below for migration reference.
- Retry a confirmed failed desktop application launch once at login. Keep this independent of the normal placement deadline and apply the same rules to all applications.
- Add a **Retry apps that fail to start at login** switch and a count of requested retries in `kworkspacerecall status`.
- Add a tagged installer, a build-only check, account deactivation and a guarded Debian uninstaller. Preserve private history and user preferences.
- Include the GNU GPL version 2 or later and test failure recovery with a disposable desktop entry and a real KWin window.

## Earlier local builds

## 0.3.0 — Automatic session layouts

- Enable saving on logout or shutdown and restoring on login by default for activated accounts. Preserve explicit choices, including paused recording and per-application privacy rules.
- Keep ordinary changes in memory. Save the first complete session-end inventory, including manual window moves. Ignore subsequent teardown events. Remove only a newly written exit revision on cancellation.
- Keep a helper restart from replaying a layout saved in the same KWin instance. Retain the private schema, existing history, placement gates and native plugin paths.
- Rework System Settings into Session, Windows and Privacy. Add graphical account activation, local save time, a wait in seconds and a sortable window list with compatible manual destinations. Retire the test shortcut from the application menu.
- Test first login without preferences, cancellation, shutdown ordering, same-session helper replacement, opt-outs and settings in a disposable profile.

## 0.2.1 — Persistent tiles and earlier placement

- Register restored windows with KWin's quick and custom tiles so visiting another virtual desktop preserves the assignment. Track background tile membership until the visible frame can be verified.
- Restore complete groups after 750 ms of stable matches, with the existing startup wait retained as the upper bound. Keep waiting for missing clients and displays.
- Exclude Plasma's pinned logout screens from capture and from older login sources without rewriting saved history.
- Added an eight-window test that checks tile ownership, visible geometry, incomplete sessions and six desktop switches.

## 0.2.0 — Native Debian installation

- Install both Qt modules under the distribution's multiarch plugin root. The launcher opens the KCM directly. Removed the path helper and temporary environment file.
- Package the helper, user service, application entry and command together. The account-specific KWin configuration retains only the placement safety gate.
- Move recognized 0.1.x installations to the package, retain shortcuts and opt-ins, and preserve custom files. The 0.1.1 and 0.1.2 switches leave the running helper and compositor in place.
- Check unpack, reinstall and removal in a disposable dpkg root. Test both modules from a private view of the package with no plugin path override and with a conflicting one.

## 0.1.2 — KWin plugin discovery

- Compose the Qt plugin path when KWin starts. The settings launcher also keeps inherited paths. Each launch adds KWorkspaceRecall exactly once.
- Upgrade the recognized 0.1.1 drop-in in place with `scripts/install-user.sh`. The user manager reload leaves the running compositor, helper, placement preferences and saved layouts alone.
- Validate installed files before refresh and removal. Roll back failed changes, retain shortcuts and preferences, and leave other plugin providers and placement scripts alone.
- Added disposable systemd process tests and a private KWin test with two real plugins. See [verification and reproduction](docs/Testing.md).

## 0.1.1 — KWorkspaceRecall

- Renamed Workspace Restore throughout the KWin module, settings, launcher, helper, session bus and build.
- Added a per-user migration that preserves the SQLite history, preferences, previous placement script state and legacy command. It requires an inactive compositor bridge and never replaces the running compositor.
- Rechecked placement with native Wayland and XWayland clients in private sessions.

## 0.1.0 — Development build

- Replaced the logging probe with an asynchronous KWin 6.6.7 bridge, Qt helper and KDE settings module.
- Added application-independent matching, manual review and a visibility-preserving work-area mapper.
- Separated promoted SQLite history from provisional captures. Added per-window fullscreen handling, session freeze, cancel and reconnect paths.
- Added isolated Wayland and XWayland fixtures, a separate placement oracle, offline Qt tests and strict API documentation checks.
- Adopted the name KTileLock for the separate fullscreen extension. Its compatibility test is still pending.

## 0.0.1 — Feasibility probe

Observed KWin's requested and applied fullscreen flags in an isolated session. Evaluated SQLite and matching separately with synthetic data.
