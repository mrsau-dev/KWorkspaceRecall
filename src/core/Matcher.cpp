/** @file Matcher.cpp
 * @brief Conservative bipartite assignment. Every uncertain edge can stay unmatched.
 */
#include "Layout.h"

namespace Restore
{
Decisions match(const Layout &saved, const Layout &live, const QSet<QString> &controlled)
{
    Decisions result;
    QMap<QString, QStringList> candidates;
    QMap<QString, int> contenders;
    QMap<QString, int> savedCount, liveCount;
    for (const auto &s : saved.windows)
        ++savedCount[s.app];
    for (const auto &s : live.windows)
        ++liveCount[s.app];

    for (auto [app, count] : savedCount.asKeyValueRange())
        result.missingCount += std::max(0, count - liveCount.value(app));
    for (auto [id, target] : saved.windows.asKeyValueRange()) {
        if (!liveCount.value(target.app))
            result.missing.insert(id);
        for (auto [handle, w] : live.windows.asKeyValueRange()) {
            if (target.app != w.app)
                continue;
            // Never weaken a persistent key into an application-only match.
            if (!target.key.isEmpty() || !w.key.isEmpty()) {
                if (target.key != w.key)
                    continue;
            } else {
                if (target.role != w.role || target.hint != w.hint)
                    continue;
                // A residual singleton in a multi-window group is not unique evidence.
                if (w.hint.isEmpty() && w.role.isEmpty() && (savedCount[w.app] != 1 || liveCount[w.app] != 1))
                    continue;
            }
            candidates[handle].append(id);
            ++contenders[id];
        }
    }
    for (auto [handle, w] : live.windows.asKeyValueRange()) {
        const auto options = candidates.value(handle);
        if (controlled.contains(handle))
            result.reasons[handle] = "user-controlled";
        else if (!savedCount.value(w.app))
            result.reasons[handle] = "new";
        else if (options.size() != 1 || contenders.value(options.first()) != 1)
            result.reasons[handle] = "ambiguous";
        else {
            result.pairs[handle] = options.first();
            result.reasons[handle] = !w.key.isEmpty()    ? "persistent key"
                                     : !w.hint.isEmpty() ? "approved hint"
                                     : !w.role.isEmpty() ? "role"
                                                         : "single application window";
        }
    }
    return result;
}
} // namespace Restore
