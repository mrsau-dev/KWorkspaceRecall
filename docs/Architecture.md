# Architecture and decisions

## Process boundary

| Component | Owns | Failure behavior |
| --- | --- | --- |
| Bridge and Placement | Borrowed KWin objects, generation-local handles, ordinary frames and one-attempt receipts | Missing helper, obsolete response or unknown target prevents a move |
| Coordinator | Current inventory, observation deadline, matching, assignment, verification and settings | Storage or conflict failure prevents new placement commands |
| History | One helper-thread SQL connection | Failed transactions roll back. Unreadable promoted rows fall back to earlier valid records |
| Settings | Preferences and local review controls | Missing helper disables active placement controls |

### Decision 1 — Keep the compositor independent of storage

The bridge coalesces notifications into full inventories at most once per 75 ms during ordinary changes. Session state changes bypass the timer. The helper receives an asynchronous call on the user's session bus at org.kde.WorkspaceRestore, object /WorkspaceRestore, interface org.kde.WorkspaceRestore1. No SQL or synchronous bus request runs in a KWin callback.

Each inventory carries a schema version, a random generation and a monotonically increasing sequence that also identifies its reply. A new event invalidates a pending plan immediately. The helper checks the bus owner of org.kde.KWin. It rejects retired generations and non-increasing sequences. A policy handshake precedes recording. The plugin uses the same request path to resynchronize after a helper restart. Each receipt names its actual assigned slot, so late caption changes cannot silently retarget that receipt.

An inventory is bounded to 256 clients and 128 desktops. The bridge stops publishing if the client limit is exceeded. The helper rejects oversized or malformed documents. Changes during a request may invalidate its reply. A dropped request can leave a window unresolved. There is no corrective retry loop.

### Decision 2 — Protect normal frames per client

A 6.6.7 probe observed the fullscreen frame while requested was true and applied was false. The inverse occurred on exit. Preserve the cached slot through both transitions. Maximized and tiled clients use geometryRestore. A client first seen fullscreen may have no known normal geometry. Its group waits, and the helper keeps partial checkpoints provisional. Independent clients continue to be sampled. The plugin never calls setFullScreen.

### Decision 3 — Refuse weak identities

Normalize the desktop file ID or resource class and partition candidates by application. A persistent key is reserved for future validated providers. The 6.6.7 adapter deliberately leaves it empty. Within a group, exact role and approved fingerprint have to agree. A plain application-only match is allowed for one saved and one live window. A match requires one candidate in each direction. Duplicates and ties stay unmatched. Controlled clients count as competitors.

This is conservative one-to-one matching with an unmatched outcome. It does not score geometry or startup order. No hardcoded application profile, desktop number or real application name is a placement rule. Missing counts are application-level deficits. They cannot identify which indistinguishable peer failed to reopen. Profiles that a client does not expose cannot be separated reliably.

### Decision 4 — Preserve destinations

Resolve stable desktop IDs first, then require a unique matching name on both sides. An empty desktop list means pinned. An unresolved desktop blocks placement. There is no ordinal-only fallback. Resolve an output by UUID or its connector when no UUID exists. A missing output falls back to the window's current output. Normalize position and size from the two logical work areas, enforce minimum sizes and clamp to the destination. Impossible minimum sizes result in a skip.

Set desktops and output before applying the frame. For a custom tile, search at most 256 nodes for a unique matching leaf. Quick tiles use edge flags. Changed layouts fall back to a normal frame. The plugin does not edit a layout, activate a client or switch the current desktop explicitly. KWin rules and client constraints can override a request. A subsequent observation compares each edge within two logical pixels. A fallback is labeled separately.

### Decision 5 — Separate promotion from capture

Schema 1 stores revisions with an incrementing ID, UTC timestamp, generation, capture reason, promotion flag and complete JSON body. The transaction boundary is the completion marker. The body contains desktop names and window slots with application identity, role, optional digest, membership, output, work area, normal frame, normalized custom tile, quick flags, maximize axes and minimized state. Display scale and orientation are represented indirectly by logical coordinates. No complete physical display inventory or activity membership is stored.

The store keeps up to 20 promoted and five provisional revisions. Identical consecutive bodies within a class reuse an ID. The helper caches immediately, debounces 750 ms, caps ordinary deferral at five seconds and checks every ten minutes. Only an explicit manual save may promote an empty layout. A freeze flushes the current model and ignores subsequent teardown updates until a fresh normal enumeration.

The startup source remains protected until every eligible saved slot has a verified placement after settling, or a manual save replaces it. A burst of two or more disappearances in one inventory keeps subsequent checkpoints provisional until manual save or a new session. This deliberately favors retaining a complete source. Missing, manually handled or ambiguous clients can leave newer changes provisional. A slow series of closes before a freeze can still look like ordinary editing.

The source of truth for session semantics here is the matching 6.6.7 implementation in src/sm.cpp. The adapter listens to EffectsHandler::sessionStateChanged and reads SessionState by name. The private test driver alone uses setState values 0 for saving, 1 for quitting and 2 for normal. The version's interface XML describes a different mapping. A simulated state sequence cannot establish the order used by a physical logout.
