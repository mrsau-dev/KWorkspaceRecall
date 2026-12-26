# KWorkspaceRecall

**0.3.0 · Development build for Kubuntu 26.04 and KWin Wayland 6.6.7**

Restore the desktop, output, frame, tile and state of windows that KDE or an application reopens. Every eligible normal application window goes through the same policy. KDE remains responsible for launching applications.

**Automatic sessions.** Open **KWorkspaceRecall** and choose **Enable for this account** once on a fresh installation. After the next Plasma Wayland login, arrange windows normally. KWorkspaceRecall saves their layout on logout, restart or shutdown and places reopened windows at the next login. No manual save or test command is required. An explicit opt-out still applies.

The [local Debian package](docs/UserTest.md) installs the KWin bridge and System Settings module in Qt's standard plugin directories. Discovery works without a plugin path override. Read the [test results and limits](docs/Testing.md) before using this development build.

## First run

Use a matching x86-64 Qt 6 and KWin development environment, CMake 3.24+, Make, GCC with C++20, Doxygen, Python 3, Qt Test, Qt SQL with SQLite, Qt DBus, Qt Wayland and KDE Frameworks 6 KCMUtils. Packaging needs dpkg-dev, desktop-file-utils and qtpaths6. The lab also needs bubblewrap with read-only overlay support, dbus-run-session, qdbus6, kwin_wayland and a functioning virtual backend.

Ubuntu's kwin-dev package omits private tile headers. Extract the matching KWin 6.6.7 source externally. The build reads those headers without compiling upstream sources. Set SDK to the prefix containing include/kwin, include/KF6, the multiarch Qt headers and lib/qt6/libexec/moc. It defaults to /usr. For example, from this repository with the matching source in a sibling directory, run

```bash
scripts/build.sh -DKWIN_SOURCE="$PWD/../kwin-6.6.7"
scripts/package-deb.sh
scripts/lab.sh 1
```

The build runs CTest and Doxygen. Open [generated API reference](builddir/docs/html/index.html) after building. See [development and packaging](docs/Development.md) for toolchain details and rollback.

## How placement works

1. The user service opens its private SQLite history and protects the last promoted layout.
2. The plugin enumerates windows on all desktops. It keeps a normal frame for each window through fullscreen changes. It never toggles fullscreen or asks KTileLock to change modes.
3. The helper evaluates all eligible windows together. It uses application identity, role and optional title fingerprints. Application-only matching requires exactly one saved and one live window in the group.
4. Uncertain pairs stay in place. Moving a window manually vetoes automatic placement. The review control supports an explicit assignment.
5. The plugin applies one accepted request per handle. KWin registers tiled windows with their destination desktops. The helper checks the visible edges after each desktop becomes active. A verified placement does not prove that a real document was identified correctly.

The default **maximum startup wait is 15 seconds**, adjustable from 0.5 to 60 seconds. When every saved destination is available and the complete set of unique matches stays stable for 750 ms, the helper can place the windows early. Title matching remains off by default. Multiple otherwise identical windows can remain ambiguous.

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

Known limits include real Plasma shutdown timing, physical display changes, KTileLock confined fullscreen, and real login performance. The prototype does not restore process memory, unsaved buffers, tabs or terminal commands.
