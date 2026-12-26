/** @file Readiness.h
 * @brief Track independent startup matches on the helper thread, without window or timer access.
 */
#pragma once
#include "core/Layout.h"

namespace Restore
{
/// A decision for one inventory. A future wakeup requests a new sample, never a delayed move.
struct ReadyWindows {
    QSet<QString> handles; ///< Stable live handles that may be checked for placement now.
    int nextMs = 0;        ///< Milliseconds to the earliest outstanding check, or zero when idle.
};

/// One bounded observation period. Destroy or reset the value on a policy or session change.
class Readiness
{
  public:
    /**
     * @brief Compare current application groups with the previous sample and forget invalidated groups.
     * @param saved Eligible saved destinations after exclusions.
     * @param live Complete current inventory, including competitors under manual control.
     * @param candidates One-to-one handle-to-slot matches with usable destinations and no vetoes.
     * @param nowMs Monotonic milliseconds since the helper started.
     * @return Handles ready in this sample and the next check interval. Missing, changed or
     * ambiguous identities never inherit time from a previous group. No I/O or placement occurs.
     */
    ReadyWindows update(const Layout &saved, const Layout &live, const QMap<QString, QString> &candidates,
                        qint64 nowMs);

  private:
    /// The full assignment must remain unchanged throughout this application's settling interval.
    struct Group {
        QMap<QString, QString> pairs; ///< Live handles and the exact saved slots they matched.
        qint64 dueMs = 0;             ///< Earliest acceptable confirmation on the caller's clock.
    };
    QMap<QString, Group> pending; ///< Only complete groups from the most recent sample.
};
} // namespace Restore
