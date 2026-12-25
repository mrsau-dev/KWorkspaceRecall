# Workspace Restore 0.0.1

Research prototype for Kubuntu x86-64, KWin 6.6.7 and Qt 6.10.2. No automatic placement. Never install this probe in a login session. It writes synthetic geometry diagnostics inline for timing experiments.

## Reproduce

Use Bash, GCC 15, matching kwin-dev and dependencies, Qt 6 base development tools, Qt Wayland, Qt SQLite driver, D-Bus and Doxygen. Set SDK to the extracted usr directory for a private SDK or omit for system headers. Run from this repository.

    bash build
    builddir/test
    doxygen Doxyfile
    bash probe

The build checks the header version. Verify the runtime with dpkg-query -W kwin-wayland before running. No install target or startup registration exists. Remove generated files with rm -r -- builddir from this directory. The probe uses a temporary HOME and private bus. No script settings need rollback.

## Evidence and decisions

The virtual run reported three desktops. Two native Wayland surfaces came from one process. The first frame changed from 700×536 to 5120×1440 with requested fullscreen true and actual false. Actual then became true. The second frame changed from 800×636 to 900×686. On exit the first returned to 700×536 while actual was still true, followed by both flags false. Repeat and inspect PROBE lines manually. The launcher exit code alone cannot certify plugin loading.

Observe Workspace::windowAdded and enumerate windows at load. Window::frameGeometryChanged can precede fullScreenChanged. Suppress samples while either flag is true. Internal UUIDs correlate events only within this run. First-buffer ordering and persistent identity remain unknown.

The observer and offline helper code are separate experiments. No transport connects them. Only the helper side uses Qt SQL. An explicit revision number protects reads across later commits. Tests inject freeze and cancellation, invalid late rows and synthetic keys. A real service still needs durable source selection, close handling, bounded history, migration, generation checks and full resync. Manual intervention before the first ordinary sample needs a separate cancellation record. The current matcher assumes trusted keys and a complete inventory. Never feed it titles as keys.

## Remaining tests in order

1. Instrument isolated plasma-workspace 6.6.7 logout and cancellation against window removal and helper exit. The current private bus runs KWin alone. Never invoke logout on the owner's bus.
2. Verify XWayland, first-buffer timing, late arrivals and confined Tile Fullscreen. Connect asynchronous capture and test interrupted writes before enabling moves.
3. Compare KDE alone, Remember Window Positions alone with KDE, then the new engine alone with KDE in disposable profiles. Prelabel ten windows across three desktops. Record missing launches separately. Repeat 30 actual restarts, check independent identity, desktop, two-pixel edge tolerance and placement latency. Test ambiguity, manual cancellation, pinned and minimized states, changed tiles and disconnected displays.
4. Add settings, exclusions, diagnostics, pause and console rollback before requesting approval for real login tests. Preserve the previous script state. Require three approved logins including restart and fullscreen shutdown.
