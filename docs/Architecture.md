# Architecture and decisions

## Process boundary

| Component | Owns | Failure behavior |
| --- | --- | --- |
| Bridge and Placement | Borrowed KWin objects, generation-local handles, ordinary frames and one-attempt receipts | Missing helper, obsolete response or unknown target prevents a move |
| Coordinator | Current inventory, observation deadline, matching, assignment, verification and settings | Storage or conflict failure prevents new placement commands |
| History | One helper-thread SQL connection | Failed transactions roll back. Unreadable promoted rows fall back to earlier valid records |
| Settings | Preferences and local review controls | Missing helper disables active placement controls |

### Decision 1 — Keep the compositor independent of storage

The bridge coalesces notifications into full inventories at most once per 75 ms during ordinary changes. Session state changes bypass the timer. The helper receives an asynchronous call on the user's session bus at org.kde.KWorkspaceRecall, object /KWorkspaceRecall, interface org.kde.KWorkspaceRecall1. No SQL or synchronous bus request runs in a KWin callback.

Each inventory carries a schema version, a random generation and a monotonically increasing sequence that also identifies its reply. A new event invalidates a pending plan immediately. The helper checks the bus owner of org.kde.KWin. It rejects retired generations and non-increasing sequences. A policy handshake precedes recording. The plugin uses the same request path to resynchronize after a helper restart. Each receipt names its actual assigned slot, so late caption changes cannot silently retarget that receipt.

An inventory is bounded to 256 clients and 128 desktops. The bridge stops publishing if the client limit is exceeded. The helper rejects oversized or malformed documents. Changes during a request may invalidate its reply. A dropped request can leave a window unresolved. There is no corrective retry loop.

### Decision 2 — Protect normal frames per client

A 6.6.7 probe observed the fullscreen frame while requested was true and applied was false. The inverse occurred on exit. Preserve the cached slot through both transitions. Maximized and tiled clients use geometryRestore. A client first seen fullscreen may have no known normal geometry. Its group waits, and the helper keeps partial checkpoints provisional. Independent clients continue to be sampled. The plugin never calls setFullScreen.

### Decision 3 — Refuse weak identities

Normalize the desktop file ID or resource class and partition candidates by application. A persistent key is reserved for future validated providers. The 6.6.7 adapter deliberately leaves it empty. Within a group, require the same role and prefer exact approved title fingerprints. A distinct client instance name can disambiguate peers if its salted digest matches uniquely. The adapter does not read titles for matching without per-app permission. For approved apps it also hashes up to eight parts separated by spaced dashes, vertical bars or middle dots. A changed title can match when the same-app group is complete, has multiple windows, neither side has an exact title match and a shared part is unique in both inventories. Any competing edge prevents assignment. Optional evidence fields are omitted when empty, so the decoder accepts earlier records. A plain application-only match is allowed for one saved and one live window. A match requires one candidate in each direction. Duplicates and ties stay unmatched. Controlled clients count as competitors.

This is conservative one-to-one matching with an unmatched outcome. It does not score geometry or startup order. No hardcoded application profile, desktop number or real application name is a placement rule. Missing counts are application-level deficits. They cannot identify which indistinguishable peer failed to reopen. Profiles that a client does not expose cannot be separated reliably.

### Decision 4 — Preserve destinations

Resolve stable desktop IDs first, then require a unique matching name on both sides. An empty desktop list means pinned. An unresolved desktop blocks placement. There is no ordinal-only fallback. Resolve an output by UUID or its connector when no UUID exists. A missing output falls back to the window's current output. Normalize position and size from the two logical work areas, enforce minimum sizes and clamp to the destination. Impossible minimum sizes result in a skip.

Set desktops and output before applying the frame. For a custom tile, search at most 256 nodes for a unique matching leaf. Quick tiles use edge flags. Changed layouts fall back to a normal frame. The plugin does not edit a layout, activate a client or switch the current desktop explicitly. KWin rules and client constraints can override a request. A subsequent observation compares each edge within two logical pixels. A fallback is labeled separately.

KWin 6.6.7 consults each desktop's tile manager when the desktop becomes active. A window-level resize request alone can appear correct until the first switch. Use `Tile::manage` to establish ownership. Background windows can have a registered owner before a client receives its resize. The bridge samples the manager's association in that interval and reports the deferred state separately. KWin applies the size on activation. The helper requires membership and matching visible edges for final verification.

### Decision 5 — Separate promotion from capture

Schema 1 stores revisions with an incrementing ID, UTC timestamp, generation, capture reason, promotion flag and complete JSON body. The transaction boundary is the completion marker. The body contains desktop names and window slots with application identity, role, optional digest, membership, output, work area, normal frame, normalized custom tile, quick flags, maximize axes and minimized state. Display scale and orientation are represented indirectly by logical coordinates. No complete physical display inventory or activity membership is stored.

The helper keeps ordinary changes in memory. Only **Save now** and the first session-end event can replace the login layout. Identical consecutive bodies reuse an ID. The store keeps up to 20 earlier saved revisions plus one cancellable exit row. Manual saves trim the saved list to 20. Up to five provisional rows from older versions can remain. No schema conversion is needed.

The bridge publishes immediately when KWin enters Saving or Quitting. Both signals can occur during one logout. The helper stops pending placement, accepts the first validated inventory and ignores subsequent client teardown. A complete exit arrangement can include manual moves, newly opened windows and intentional closes. Unverified placements from the previous login do not veto this save. Empty or incomplete inventories, suspended recording and a disabled exit preference preserve the earlier layout. An application first seen in fullscreen can make the inventory incomplete.

The database transaction commits on the first signal because the helper may never receive a second one. If the same KWin generation returns to Normal, the helper deletes only the exit row it just created. The DELETE checks its ID, generation, reason and position as the latest saved row. A reused manual save stays intact. A new KWin generation loads the latest valid saved row. If its generation already matches the bridge, a restarted helper skips automatic replay in that session. A missing or interrupted exit signal can leave an older layout in place. KWin never waits for storage or for the helper.

Plasma can present one pinned logout screen per output before KWin announces the session freeze. The helper removes these shell surfaces from incoming inventories and from the in-memory view of legacy checkpoints. This leaves historical rows intact and avoids waiting for logout screens that cannot reopen.

### Decision 6 — Place ready applications independently

The configured deadline starts with the first usable client. The helper still matches the entire inventory. It groups eligible pairs by application and compares the number of pairs with both saved and live counts. Each complete group needs an unambiguous assignment, ordinary geometry, connected outputs and resolvable desktops. A missing monitor or a fullscreen placeholder delays the affected application. A placeholder without any application ID can be a competitor for any window, so it suspends all early decisions.

The helper tracks the exact handle-to-slot pairs on a monotonic clock. On the normal path, a single window needs 150 ms of stability, equivalent to two normal bridge sampling intervals. Multiple windows of one application retain a 750 ms guard for changes in roles or approved titles. A change invalidates only that group's previous time. The earliest pending check triggers a fresh inventory through one shared timer. Before sending moves, the helper rechecks identity, destination, manual intervention and competing scripts. KWin can still reject a stale response.

Each receipt reserves its destination for the session even if the window closes or becomes user-controlled. The original deadline remains available for unresolved groups and missing outputs. It ends when all destinations have receipts or the configured wait expires. At expiry the normal partial placement and output fallback rules apply. A confirmed launch failure retains its separate retry interval. No additional disk writes or blocking calls run in KWin.

The source of truth for session semantics here is the matching 6.6.7 implementation in src/sm.cpp. The adapter listens to EffectsHandler::sessionStateChanged and reads SessionState by name. The private test driver alone uses setState values 0 for saving, 1 for quitting and 2 for normal. The version's interface XML describes a different mapping. A simulated state sequence cannot establish the order used by a physical logout.

### Decision 7 — Retry only a confirmed login launch failure

Both placement gates, an earlier session layout, automatic placement and the retry preference must be active. Twelve seconds after the first inventory, the helper runs a read-only child process with a four-second timeout. This gives the previous instance time to finish closing. The probe checks monotonic systemd timestamps for this helper, Plasma session restoration and transient graphical app services. The helper must have started before session restoration. A candidate must start during the first eight seconds of restoration and exit unsuccessfully within six seconds. A newer launch of the same desktop entry supersedes earlier failures. A late scan, missing bus, stale unit or disabled account causes no launch.

The probe validates SourcePath against the installed XDG entry, filters hidden and terminal apps and returns the desktop ID and optional StartupWMClass. A fresh KWin inventory must confirm that an eligible saved app is absent. Any app already observed, manually closed, excluded or ambiguously associated stays untouched. The helper issues at most one KDE launch per eligible application. It passes only the installed desktop ID to kstart. No raw command, URL, project name or command arguments are saved or replayed.

Applications started by either launch policy get another 30 seconds to appear. A stable pair still needs a fresh inventory, ordinary geometry, no competing placement script and the same identity checks as other windows. The request count measures dispatch. The next inventory checks whether any windows appeared. Pausing, forgetting, applying settings, manually saving or beginning logout cancels pending retry work.

### Decision 8 — Place a known singleton during window creation

The helper can send a one-use destination to KWin after the privacy handshake. It must be the only saved slot in an absent group, with a connected output, resolved desktops and no title or persistent-key requirement. The approval has a shared monotonic deadline. A refresh, topology change, session transition or helper disconnect discards pending approvals. A client already on its saved desktop uses normal checks.

On windowAdded, the bridge verifies the app, role, ordinary geometry, lack of live competitors and current KWin script state locally. The callback can apply the normal placement routine immediately. Consumed IDs survive a close before the first regular inventory. This guards against reuse. Early startup, changing identifiers and delayed client buffers can still produce visible transitions.

### Decision 9 — Require approval to start skipped applications

The helper intersects LaunchApps with saved, eligible applications. It supplies that list to the existing login probe over a private pipe. The probe checks the login boundary, Plasma restore state, app services and scopes, and installed XDG launchers. It rejects ambiguous IDs or classes and attempts already visible to systemd. A missing request requires explicit consent even when failed-launch retry is on. A failed unit cannot use the missing-app route to bypass disabled retry. A fresh inventory and conflict check precede the one allowed KDE request. External launchers can still race the last observation.

### Decision 10 — Keep history restore separate from login

Layouts reads up to twenty validated promoted revisions, newest first. The preview contains save metadata and eligible application IDs and desktop names. RestoreRevision reopens the selected record and remembers eligible handle-to-slot pairs, their manual intervention counters and a unique token. The bridge must echo the token in a fresh inventory within two seconds. Both processes check for subsequent user intervention. Only unchanged matches can replace earlier placement receipts. The helper verifies the resulting positions against the selected revision. It keeps the login source, cancellation bookkeeping and SQLite rows intact. A later explicit save or successful session exit can still promote a new layout.
