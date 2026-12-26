/** @file Placement.h
 * @brief KWin 6.6.7 adapter. Pointers are borrowed for one compositor-thread call only.
 */
#pragma once
#include "core/Layout.h"
namespace KWin
{
class Window;
}
namespace Restore
{
/// Return the connected output IDs on KWin's thread. No mutations. Empty during output initialization.
QJsonArray outputIds();

/**
 * @brief Read one normal client and its tile membership on the compositor thread without changing KWin.
 * @param window Live client borrowed for this call.
 * @param app Normalized application identity.
 * @param hint Optional approved title fingerprint.
 * @param previous Last usable ordinary geometry for this handle, if any.
 * @param observation Receives transient tile registration and deferred-resize flags. Never stored in history.
 * @return Captured placement or no value during transitions or invalid geometry. Ignore flags on failure.
 */
std::optional<Slot> sample(KWin::Window *window, const QString &app, const QString &hint,
                           const std::optional<Slot> &previous, QJsonObject &observation);
/// Apply a validated target once on the compositor thread. Return measured expectations or a skip reason.
QJsonObject place(KWin::Window *window, const Slot &target);
} // namespace Restore
