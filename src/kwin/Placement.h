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
/// Read a normal client on the compositor thread. Return empty on transitions or unsupported geometry.
std::optional<Slot> sample(KWin::Window *window, const QString &app, const QString &hint,
                           const std::optional<Slot> &previous);
/// Apply a validated target once on the compositor thread. Return measured expectations or a skip reason.
QJsonObject place(KWin::Window *window, const Slot &target);
} // namespace Restore
