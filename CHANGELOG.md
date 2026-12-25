# Changelog

## 0.1.0 — Development build

- Replaced the logging probe with an asynchronous KWin 6.6.7 bridge, Qt helper and KDE settings module.
- Added application-independent matching, manual review and a visibility-preserving work-area mapper.
- Separated promoted SQLite history from provisional captures. Added per-window fullscreen handling, session freeze, cancel and reconnect paths.
- Added isolated Wayland and XWayland fixtures, a separate placement oracle, offline Qt tests and strict API documentation checks.
- Adopted the name KTileLock for the separate fullscreen extension. Its compatibility test is still pending.

## 0.0.1 — Feasibility probe

Observed KWin's requested and applied fullscreen flags in an isolated session. Evaluated SQLite and matching separately with synthetic data.
