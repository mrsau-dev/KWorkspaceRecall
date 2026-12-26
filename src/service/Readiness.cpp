/** @file Readiness.cpp
 * @brief Keep slow applications and missing outputs from delaying unrelated stable clients.
 */
#include "Readiness.h"
#include <utility>

namespace Restore
{
ReadyWindows Readiness::update(const Layout &saved, const Layout &live,
                               const QMap<QString, QString> &candidates, qint64 nowMs)
{
    // A single ordinary window gets two bridge sampling intervals to settle. Multiple
    // windows need the longer guard for changing roles, delayed titles and launch placeholders.
    constexpr int singleMs = 150;
    constexpr int multipleMs = 750;
    QMap<QString, int> expected, observed;
    for (const auto &slot : saved.windows)
        ++expected[slot.app];
    for (const auto &window : live.windows)
        ++observed[window.app];

    QMap<QString, Group> current;
    for (auto [handle, id] : candidates.asKeyValueRange()) {
        const auto slot = saved.windows.constFind(id);
        const auto window = live.windows.constFind(handle);
        if (slot != saved.windows.cend() && window != live.windows.cend() && slot->app == window->app)
            current[slot->app].pairs.insert(handle, id);
    }

    ReadyWindows result;
    for (auto it = current.begin(); it != current.end();) {
        const auto count = it->pairs.size();
        if (count != expected.value(it.key()) || count != observed.value(it.key())) {
            it = current.erase(it);
            continue;
        }
        const auto previous = pending.constFind(it.key());
        if (previous != pending.cend() && previous->pairs == it->pairs)
            it->dueMs = previous->dueMs;
        else
            it->dueMs = nowMs + (count == 1 ? singleMs : multipleMs);
        if (nowMs >= it->dueMs) {
            for (auto pair = it->pairs.cbegin(); pair != it->pairs.cend(); ++pair)
                result.handles.insert(pair.key());
        } else {
            const int remaining = int(it->dueMs - nowMs);
            if (!result.nextMs || remaining < result.nextMs)
                result.nextMs = remaining;
        }
        ++it;
    }
    pending = std::move(current);
    return result;
}
} // namespace Restore
