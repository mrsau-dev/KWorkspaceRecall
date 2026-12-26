/** @file Matcher.cpp
 * @brief Conservative bipartite assignment. Every uncertain edge can stay unmatched.
 */
#include "Layout.h"

namespace Restore
{
/// Index same-app evidence including controlled clients. Local to a single pure matching pass.
struct Evidence {
    QMap<QString, int> count; ///< All clients, including placeholders with a usable cached frame.
    QMap<QString, QMap<QString, int>> parts; ///< Count titles and components per app to reject shared labels.
    /// Count each validated component once per window. Empty hints contribute no evidence. No I/O.
    explicit Evidence(const Layout &layout)
    {
        for (const auto &s : layout.windows) {
            ++count[s.app];
            if (!s.hint.isEmpty())
                ++parts[s.app][s.hint];
            for (const auto &part : s.parts)
                ++parts[s.app][part];
        }
    }
};

/// Accept changed titles only for complete same-app groups with unique component evidence on both sides.
/// Exact titles take precedence. Multiple competing edges are resolved by the caller via refusal.
static bool related(const Slot &target, const Slot &w, const Evidence &saved, const Evidence &live)
{
    if (w.hint.isEmpty() || target.hint.isEmpty() || target.parts.isEmpty() || w.parts.isEmpty() ||
        saved.count.value(w.app) < 2 || saved.count.value(w.app) != live.count.value(w.app))
        return false;
    const auto before = saved.parts.value(w.app);
    const auto after = live.parts.value(w.app);
    if (before.contains(w.hint) || after.contains(target.hint))
        return false;
    for (const auto &part : w.parts)
        if (target.parts.contains(part) && before.value(part) == 1 && after.value(part) == 1)
            return true;
    return false;
}

Decisions match(const Layout &saved, const Layout &live, const QSet<QString> &controlled)
{
    Decisions result;
    QMap<QString, QStringList> candidates;
    QMap<QString, int> contenders;
    const Evidence before(saved), after(live);
    const auto &savedCount = before.count;
    const auto &liveCount = after.count;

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
                if (target.role != w.role || (target.hint != w.hint && !related(target, w, before, after)))
                    continue;
                if (savedCount.value(w.app) != 1 || liveCount.value(w.app) != 1) {
                    // Instance names can separate two clients with identical roles and titles.
                    // Missing names never break a tie, including for old saved layouts.
                    if (!w.instance.isEmpty() && !target.instance.isEmpty() && target.instance != w.instance)
                        continue;
                    if (w.hint.isEmpty() && w.role.isEmpty() &&
                        (w.instance.isEmpty() || w.instance != target.instance))
                        continue;
                }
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
            const auto target = saved.windows.value(options.first());
            result.reasons[handle] = !w.key.isEmpty()        ? "persistent key"
                                     : w.hint != target.hint ? "unique title component"
                                     : !w.hint.isEmpty()     ? "approved hint"
                                     : !w.role.isEmpty()     ? "role"
                                     : !w.instance.isEmpty() && w.instance == target.instance
                                         ? "instance name"
                                         : "single application window";
        }
    }
    return result;
}
} // namespace Restore
