# Verification record and release gates

## KWorkspaceRecall 0.0.2

Build the Debian package first. Each command starts a private bus and virtual KWin with a disposable home. The fixtures never start personal applications.

| Command | Checks |
| --- | --- |
| `WR_STAGGERED=1 scripts/lab.sh 5` | Check two cross-desktop clients on the first event-loop turn after windowAdded. Check frame edges separately. A closed and reopened client cannot reuse its destination. A manual move of the third client wins. |
| `WR_PROJECTS=1 scripts/lab.sh 1` | Reorder three same-app clients, change the document part of every title, delay one identity and check the saved bodies for raw labels. |
| `WR_MISSING=1 scripts/lab.sh 1` | With failure retry off and one approved app, simulate no Plasma launch. Count exactly one real fixture launch through KDE and check the resulting desktop and frame. |
| `WR_RETRY=1 scripts/lab.sh 1` | Simulate an early failed unit and verify exactly one additional attempt. |
| `WR_HISTORY=1 scripts/lab.sh 1` | Save two arrangements, inspect redacted previews, restore both ways, reject an unknown ID, cancel logout and enforce an exclusion. |

The private login fixtures use a stand-in systemd service for launch metadata. The service exits before KDE dispatches the request. A bus activation warning in this fixture is expected. The test checks the launch count and resulting windows directly.

The release checks also exercise a five-tab settings panel, ten-window Wayland and XWayland sessions, tile ownership on inactive desktops and unavailable monitors. The callback check measures desktop membership before the next event-loop turn. It cannot establish which physical frame a user saw, how fast a particular app starts or whether it reopens a document. Verify those separately at the next real login.

## KWorkspaceRecall 0.0.1

The installer suite runs the Bash entry point through standard input with a temporary home, simulated GitHub requests and an inert archive. It checks numeric ordering across pages, preview filtering, version pins, option forwarding, bad inputs, incomplete downloads, version mismatches and cleanup. Run `python3 -I -B tests/test_installer.py` to reproduce it without a network connection. Use `./install.sh --check` for a separate online test of the stable tag.

The 0.0.1 staggered test saved three independent synthetic apps on different desktops with default preferences. It started two of them a second apart, keeping the third closed during measurement. KWin timestamped each window's arrival and its change to the correct desktop. A separate script checked all four window edges.

On this virtual KWin desktop the 0.0.0 package took 14,582 ms and 13,444 ms for the first and second apps in one replay. With independent placement, ten observations across five replays ranged from 297 to 315 ms. These intervals begin at KWin's window-added signal and exclude application launch time. A physical login can differ. The first frame can still appear on the current desktop.

The offline clock tests cover overlapping checks, late arrivals, disappearing candidates, competing windows, manual control, and changed assignments within one app. The tile lab keeps its five-second fallback checks for incomplete groups and missing monitors.

## KWorkspaceRecall 0.0.0

Run `WR_RETRY=1 scripts/lab.sh 1` after packaging. The seed session saves a labeled window. A new session launches a disposable program that exits with code 16 once. A private D-Bus fixture supplies the failed unit metadata. The packaged scanner resolves an installed desktop entry by its window class, KDE launches the program again, and the virtual compositor independently checks the restored desktop and four frame edges. The fixture asserts exactly two launch attempts total. The lab never requests a real desktop login or retries a personal application.

The offline failure tests cover another nonzero exit code, old and late attempts, clean exits, a newer launch, service restarts, invalid paths, hidden apps and terminal entries. Account tests simulate cancelled removal, unrelated APT removals, APT failure, account deactivation and removal with saved preferences. Historical migration tests run only with the relevant full Git history. Use a full clone to reproduce them.

A successful synthetic recovery does not guarantee a particular application can reopen a document. The retry depends on the user manager retaining a matching transient service. Test a real logout separately.

## KWorkspaceRecall 0.3.0

Run `scripts/build.sh`, `scripts/package-deb.sh`, `tests/package.sh` and `scripts/lab.sh 1` in the [matching build environment](Development.md). The settings suite loads the native module offscreen, checks its three tabs and offline actions, exercises explicit opt-outs and Defaults, and verifies the original 1,021 ms wait survives an unrelated edit. The private KWin lab selects an ambiguous row in the packaged module and checks for ten compatible destinations.

The session tests use KWin's real session-state interface on a private bus. A fresh account without any preference keys or saved history restored a single labeled window with the correct desktop and geometry. The ten-window case only opts into synthetic fingerprints and a shorter test deadline. No automatic options are set explicitly. The test checks that ordinary activity leaves the history empty, cancelling the first save rolls back that row, a second exit records the layout once, and a later geometry change during teardown leaves the saved frame intact. The next virtual login verifies window edges and desktops using independent labels.

The same suite exercises manual changes while prior slots are unverified, disabled saving, empty captures, explicit manual save, history clearing and a helper restart in the same compositor. The [tile test](#kworkspacerecall-021) now seeds with a direct quit and inspects a cancellable save before visiting the background desktops. The tests never log out the active user. Confirm actual Plasma logout and shutdown on the target machine separately.

## KWorkspaceRecall 0.2.1

Run `WR_TILES=1 scripts/lab.sh 1` with a built package. Add `WR_PEER_ID=tilefullscreen` to load the separate fullscreen plugin in the private test profile. The fixture creates eight labeled windows across three desktops, records visible frame bounds, reopens the clients in reverse order and visits every desktop twice. It checks the actual owner list of each KWin tile and compares measured frames within two logical pixels. It also inspects a checkpoint taken before the background desktops were visited.

With 0.2.0 the first desktop switch lost all three tile memberships on the visited desktop. The corrected build passed all eight windows over six switches. With a five-second maximum, one virtual run observed all eight placement receipts in 1.34 seconds from client launch. The missing-window and missing-output cases waited for the configured deadline. These times are for synthetic clients on a private display. Real applications can take longer to reopen.

The full Wayland run also passed the ten-window replay, manual intervention, multiple ambiguous clients, a helper crash, fullscreen, cancellation, state restoration, exclusion and history clearing. The XWayland replay verified ten of ten windows with private X11 sockets and software rendering. All three CTest suites, the documentation check and the selected Clang checks passed. A physical login with this build remains to be checked.

## KWorkspaceRecall 0.2.0

The local Debian build passed all three CTest suites. The eight account tests use disposable homes, synthetic SQLite data, real KConfig tools and test substitutes for systemd and D-Bus. They cover fresh activation, repeat activation, migration from 0.1.0 through 0.1.2, refusal of edited files, recovery after injected failures, deactivation and preservation of opt-ins and shortcuts. Historical fixtures require local Git history.

The package test unpacked the same archive twice into a disposable dpkg root, verified checksums and removed the package while retaining an unrelated plugin fixture. APT's simulation selected only KWorkspaceRecall. The virtual lab exercised the archive under a read-only overlay of /usr, with a separate home, runtime directory and session bus. The test reads process mappings to verify the actual locations of both the KWin module and the offscreen settings module.

| Discovery condition | KWin reported both IDs | Replayed window placements |
| --- | --- | --- |
| No plugin path override | Yes | 10/10 |
| Unrelated directory replacing the plugin path | Yes | 10/10 |

Both runs loaded `kworkspacerecall` and KTileLock's `tilefullscreen` from standard plugin directories. Only the disposable profile enabled the second plugin for these tests. The full single-cycle Wayland suite also passed ambiguity handling, manual intervention, helper recovery, fullscreen capture, cancellation, pinned and tiled windows, pause, exclusions and history deletion. Confined fullscreen and a real post-migration login remain separate checks.

To reproduce after building the package, use an installed second plugin's ID. Omit WR_PEER_ID to run the full single-plugin suite. Set WR_INSTALLED=1 to test the installed files directly.

```bash
tests/package.sh
WR_PEER_ID=tilefullscreen scripts/lab.sh 1
WR_PEER_ID=tilefullscreen WR_CONFLICT=1 scripts/lab.sh 1
```

## KWorkspaceRecall 0.1.2 (historical)

This release used an additive startup hook. Process tests passed for both provider orders, stale-file cleanup, failed helpers and both removal orders. Version 0.2.0 retired this mechanism and its test harness.

## KWorkspaceRecall 0.1.1

The renamed build passed a clean compilation, both CTest targets, Doxygen coverage for 86 indexed functions, signals and slots, and a staging install and removal. Three fresh Wayland restore launches checked 30 labeled placements, with all 30 passing. The separate reversed XWayland run passed 10 of 10. The state, ambiguity, intervention, crash recovery, fullscreen and privacy cases passed again. The installed plugin and helper recognized one synthetic client on a private bus and the settings module opened offscreen. No live login or restart was performed.

## Original validation

Development build 0.1.0. Tested engine revision `d76ce8b`. The final packaging and documentation commit retains that engine. The synthetic fixture uses one application process and ten labeled windows on three virtual desktops at 5120 × 1440 logical pixels. No real desktop, login credentials or browser history are involved.

## Reproduce

After [building](Development.md), choose the required check from the repository root.

```bash
scripts/lab.sh 1
scripts/lab.sh 30
WR_STATES=1 scripts/lab.sh
WR_XCB=1 scripts/lab.sh
WR_BASELINE="$HOME/.local/share/kwin/scripts/rememberwindowpositions" scripts/lab.sh
```

Always use the launcher. It creates a disposable home, XDG runtime directory and D-Bus session with no inherited display. The test driver checks the virtual KWin process ID against the bus owner. The baseline requires the indicated script directory. It loads the script through a temporary link, with KWorkspaceRecall disabled and no helper. Only the lab configuration is edited. No real system logout or restart command is used.

## What the measurements establish

Before capture, label *n* is assigned to desktop 1 + (*n* modulo 3). Its expected frame has left edge 80 + 830 × (*n* modulo 4), top edge 60 + 360 × floor(*n* / 4), width 500 and height 356. The driver compares these independent expectations with KWin's observed frames and memberships. It checks for absent or duplicate labels as well as incorrect positions. A successful helper status alone cannot pass the test.

| Check | Observed result |
| --- | --- |
| Clean CMake build, CTest and Doxygen | Both test executables passed. The active index contained 86 documented C++ functions, signals and slots |
| Formatting and selected static checks | ClangFormat 21 and Clang-Tidy 21 passed for project sources |
| Offline matching | 30 deterministic permutations, 300 expected assignments. Duplicate keys and identical peers remained unassigned |
| SQLite fault handling | Forced insert abort rolled back, corrupt newest row fell back, unsupported schema refused |
| Native Wayland | 30 fresh virtual compositor and helper launches, 300 of 300 correct labels, memberships and frames within two logical pixels per edge |
| Launch timing | 1.237 s median and 1.305 s nearest-rank p95 for the full group. The test uses a 900 ms observation period |
| XWayland | Separate capture and reversed reopening, 10 of 10 correct labels, desktops and frames |
| Ambiguity and intervention | Two same-title clients skipped. Explicit assignment succeeded, repeat refused. One manual desktop choice survived while the other nine were placed |
| Session simulation | Preserved a normal frame and a second client's edit during fullscreen. Exercised saving, cancellation, quitting and KWin's private closeWaylandWindows call |
| Helper failure | Killed the helper with clients present. KWin stayed responsive. A new helper enumerated and restored all ten windows |
| State checks | Independent checks confirmed pinned, minimized, maximized and actual custom tile membership |
| Privacy and controls | Pause prevented placement, whole-app exclusion removed both clients, Forget cleared the SQLite rows and suspended capture |
| Settings and packaging | Offscreen KDE factory loaded and defaulted to observation. Staged install and removal preserved an unrelated file |

The native suite creates a protected layout once, reverses the creation order on the first measured launch and uses 29 seeded shuffles. One caption becomes identifiable after 320 ms. The clients share an explicitly enabled title-fingerprint rule. Without that rule, equal application IDs and empty roles do not distinguish these ten windows. The suite checks one group confirmation time per launch. It does not measure per-window latency from unique identification. The 15-second default can add substantial delay.

An earlier state test failed because a delayed temporary title prevented the seed script from identifying the client to maximize. The corrected fixture now checks that the captured revision contains exactly one maximized window before testing restore.

## Comparison on one reversed synthetic reopening

| Virtual configuration | Expected desktop | Expected desktop and all four edges |
| --- | ---: | ---: |
| Bare KWin | 4/10 | 0/10 |
| KWin with Remember Window Positions 7.0.1 | 4/10 | 0/10 |
| KWin with KWorkspaceRecall and approved fingerprints | 10/10 | 10/10 |

The first two configurations had ten correct initial placements. Four labels belong on the startup desktop, so default placement alone can explain four matches. The comparison used a temporary Remember Window Positions profile with session restore enabled and a one-second backup interval. Its private settings contained ten synthetic label occurrences after closing the seed clients. The driver allowed roughly 18 seconds after reopening. The owner's configuration and ten-minute preference were not changed.

This exercise compares a single virtual workload. It does not run full Plasma session management or establish general superiority over another tool. The fixture's names differ by digits, and matching policies can treat digits differently. Ordinary browser titles may change or be indistinguishable. No conclusion about the cause of a previous real-session misplacement follows.

## Manual sequence before deployment

Use disposable sessions first. Record expected identity, desktop, output and frame before each run. Separate wrong moves from unresolved, missing, excluded, user-controlled, constrained and verified results.

1. Run the single-cycle lab. Inspect the state, cancellation and ambiguity outcomes. Repeat with XWayland.
2. In an isolated Plasma profile, confirm the ordering of real session-manager requests, client closes and helper exit. Cancel one logout. Check that a later move becomes a promoted revision.
3. Add KTileLock to the isolated profile. Compare ordinary fullscreen and confined fullscreen while resizing an unrelated window. Check focus and confirm no repeated resize or mode change.
4. Test quick tiles, a changed Meta+T layout, alternate scaling and a disconnected monitor. Verify fallback visibility and the stored destination. Restore minimized and maximized clients to ordinary size.
5. Measure compositor overhead during repeated drags, idle wakeups and delayed client identification. Include a slow application arriving after the observation deadline. Exercise conflicting KWin rules, helper disconnects and an interrupted on-disk write.
6. Rehearse disable and rollback in a disposable graphical profile. Keep the original placement script's state and configuration. Never run both automatic engines together.
7. Obtain explicit approval before enabling the plugin on the owner's desktop or logging out. Require at least three approved real login tests, including a restart and a shutdown during fullscreen playback. A virtual KWin cycle cannot substitute for these.

## Remaining gaps

KTileLock's confined-fullscreen behavior, real Plasma logout ordering, power loss, multiple physical displays, live applications, focus behavior and performance under load remain unverified. The first mapped frame is observed after KWin announces the client. No before-first-buffer placement guarantee is made. Matching after the deadline requires review or a new explicit attempt. Snapshot migration beyond initial schema creation, a full physical topology inventory, app-specific profile identifiers and general application relaunch are outside this build.
