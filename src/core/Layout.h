/**
 * @file Layout.h
 * @brief Application-independent model shared by the helper and the KWin adapter.
 *
 * All coordinates are global logical pixels. These value types own their data and
 * may be copied between threads. Mutate each instance on one thread only.
 */
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QRectF>
#include <QSet>
#include <optional>

/// KWorkspaceRecall's protocol, model, and deterministic placement policy.
namespace Restore
{
/// A bounded inventory prevents a corrupt checkpoint from driving unlimited work.
constexpr int MaxWindows = 256;

/// Ordinary geometry acceptance, independent of unrelated clients.
enum class CaptureResult {
    Accepted,          ///< First usable frame or a settled change.
    Unchanged,         ///< Duplicate notification.
    FullscreenPending, ///< Requested and applied modes disagree.
    FullscreenActive,  ///< Fullscreen belongs to the application or KTileLock.
    InvalidGeometry    ///< Empty, non-finite, or implausibly large frame.
};

/// Store the last ordinary logical frame for one live handle.
class WindowGeometryTracker
{
  public:
    /// Start with an optional previous frame on the owner's thread. Invalid input means unknown.
    explicit WindowGeometryTracker(QRectF previous = {}) noexcept;
    /**
     * @brief Accept one ordinary sample on the owner's thread without I/O or exceptions.
     * @param frame Logical frame or the compositor's normal restore frame when maximized/tiled.
     * @param requested Whether fullscreen has been requested.
     * @param active Whether KWin has already applied fullscreen.
     * @return The decision. Rejection always preserves the previous frame.
     */
    [[nodiscard]] CaptureResult capture(QRectF frame, bool requested, bool active) noexcept;
    /// Return an owned copy on the same thread, or no value before the first accepted frame.
    [[nodiscard]] std::optional<QRectF> normalFrame() const noexcept;

  private:
    std::optional<QRectF> normal; ///< Never populated with temporary fullscreen bounds.
};

/// A saved slot. Session-local handles live in the enclosing map and never prove identity.
struct Slot {
    QString app;            ///< Normalized application ID or resource class.
    QString role;           ///< Optional window role, scoped to this app.
    QString hint;           ///< Opt-in digest of a caption, never the caption itself.
    QStringList parts;      ///< Opt-in salted digests of bounded, distinct title components.
    QString instance;       ///< Salted application instance name, when distinct from the class.
    QString key;            ///< Reserved for a validated persistent session key. Empty on KWin 6.6.7.
    QStringList desktops;   ///< Stable IDs. Empty explicitly means pinned to all desktops.
    QString output;         ///< Output UUID with connector fallback.
    QRectF area;            ///< Work area at capture, excluding panels.
    QRectF frame;           ///< Ordinary geometry for unmaximize and untile.
    QRectF tile;            ///< Normalized custom region or empty for untiled and quick tiles.
    int quick = 0;          ///< KWin quick-tile edge flags.
    int maximize = 0;       ///< Vertical and horizontal flags.
    bool minimized = false; ///< Applied last to avoid exposing a minimized client.
};

/// Complete inventory. Metadata is stored alongside the slots for name-based recovery.
struct Layout {
    QMap<QString, QString> names; ///< Desktop ID to display name. Names may collide.
    QMap<QString, Slot> windows;  ///< Snapshot-local handle to saved placement.
};

/// Match decisions are reportable without exposing titles or paths.
struct Decisions {
    QMap<QString, QString> pairs;   ///< Live handle to reserved saved slot.
    QMap<QString, QString> reasons; ///< Disposition per live handle.
    int missingCount = 0;  ///< Count deficits per application without guessing which duplicate is absent.
    QSet<QString> missing; ///< Saved slots without any compatible live group.
};

/// Return whether a rectangle is finite, positive-sized and inside the supported coordinate range. Pure.
bool usable(QRectF r) noexcept;
/// Normalize a desktop ID or class on any thread. Return empty for missing identity.
QString normalize(QString app);
/// Remove Plasma's pinned logout surfaces from an inventory in place. No I/O or failure result.
void removeLogoutSurfaces(Layout &layout);
/// Return a JSON array of four logical components. Pure, no validation.
QJsonArray rect(QRectF r);
/// Decode four numeric components on any thread. Malformed values yield an empty frame.
QRectF rectangle(QJsonValue value);
/// Serialize a slot without live flags on any thread. Validation belongs to the persistence boundary.
QJsonObject encode(const Slot &s);
/// Decode one canonical slot. Return no value for bad types, bounds or state combinations. Pure.
std::optional<Slot> decode(QJsonObject value);
/// Serialize an inventory to canonical schema 1 JSON on any thread. Does not write storage.
QByteArray serialize(const Layout &layout);
/// Validate a complete revision on any thread. Reject the entire document if any slot is invalid.
std::optional<Layout> parse(const QByteArray &bytes);
/// Resolve each membership by ID or unique saved and live name. Return false without partial mutation on conflict.
bool resolveDesktops(Slot &target, const Layout &saved, const Layout &live);
/// Map ordinary geometry into a new work area on any thread. Empty means the constraints cannot be met.
QRectF project(QRectF frame, QRectF from, QRectF to, QSizeF minimum = QSizeF(1, 1));
/// Compare corresponding edges within two logical pixels. Invalid rectangles never agree. Pure.
bool near(QRectF a, QRectF b) noexcept;
/**
 * @brief Find unopposed identities in a single inventory. The caller checks stability before placement.
 * @param saved Protected source inventory.
 * @param live Entire current group, including windows under manual control.
 * @param controlled Handles that cannot be moved, but still count as competing evidence.
 * @return Reservations and reasons. Ambiguous groups remain unassigned.
 * @note Pure. Never use startup order, desktop or frame as an identity tie-breaker.
 */
Decisions match(const Layout &saved, const Layout &live, const QSet<QString> &controlled = {});
} // namespace Restore
