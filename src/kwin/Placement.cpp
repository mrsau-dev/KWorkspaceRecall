/** @file Placement.cpp
 * @brief Translate private KWin 6.6.7 window, output and tile objects into portable values.
 */
#include "Placement.h"
#include <core/output.h>
#include <tiles/tilemanager.h>
#include <window.h>
#include <workspace.h>

namespace Restore
{
using namespace KWin;

/// Prefer the output UUID. A connector name is only a fallback when the device has no UUID.
static QString identity(LogicalOutput *output)
{
    return output->uuid().isEmpty() ? output->name() : output->uuid();
}

QJsonArray outputIds()
{
    QJsonArray result;
    for (auto *output : workspace()->outputs())
        result.append(identity(output));
    return result;
}

std::optional<Slot> sample(KWin::Window *w, const QString &app, const QString &hint,
                           const std::optional<Slot> &previous, QJsonObject &observation)
{
    if (!w->output() || w->isRequestedFullScreen() || w->isFullScreen() ||
        w->requestedMaximizeMode() != w->maximizeMode() || w->requestedTile() != w->tile())
        return {};
    Slot s;
    s.app = app;
    s.role = w->windowRole().left(128);
    s.hint = hint;
    for (auto *d : w->desktops())
        s.desktops.append(d->id());
    auto *desktop = w->desktops().value(0, VirtualDesktopManager::self()->currentDesktop());
    s.output = identity(w->output());
    s.area = workspace()->clientArea(MaximizeArea, w->output(), desktop);
    s.maximize = int(w->maximizeMode());
    s.minimized = w->isMinimized();
    auto *tile = w->tile();
    // A tile on an inactive desktop owns the window before the client can display its final frame.
    // Preserve that association even if the session is saved before the user visits the desktop.
    if (!tile && !w->isOnCurrentDesktop() && !s.maximize) {
        if (auto *manager = workspace()->tileManager(w->output()))
            tile = manager->tileForWindow(w, desktop);
    }
    if (tile) {
        observation["registered"] = tile->windows().contains(w);
        observation["deferred"] = !w->tile();
        if (tile->quickTileMode() == QuickTileFlag::Custom)
            s.tile = tile->relativeGeometry();
        else
            s.quick = int(tile->quickTileMode());
    }
    // Use restore geometry for maximized or tiled clients, never their temporary display rectangle.
    WindowGeometryTracker tracker(previous ? previous->frame : QRectF{});
    const QRectF candidate = (w->tile() || s.maximize) ? w->geometryRestore() : w->frameGeometry();
    const auto decision = tracker.capture(candidate, false, false);
    if (decision == CaptureResult::InvalidGeometry && !tracker.normalFrame())
        return {};
    s.frame = *tracker.normalFrame();
    if (s.app.isEmpty() || !usable(s.area) || s.output.isEmpty())
        return {};
    return s;
}

/// Return a unique leaf with matching normalized bounds. Never mutate the user's Meta+T layout.
static Tile *compatible(TileManager *manager, VirtualDesktop *desktop, const Slot &s)
{
    if (!manager)
        return nullptr;
    if (s.quick) {
        auto *quick = manager->quickRootTile(desktop);
        return quick ? quick->tileForMode(QuickTileMode::fromInt(s.quick)) : nullptr;
    }
    if (!s.tile.isValid())
        return nullptr;
    auto *root = manager->rootTile(desktop);
    if (!root)
        return nullptr;
    QList<Tile *> remaining = root->childTiles();
    Tile *result = nullptr;
    int budget = 256;
    while (!remaining.empty() && --budget > 0) {
        auto *t = remaining.takeLast();
        if (t->isLayout())
            remaining.append(t->childTiles());
        else if (QRectF(t->relativeGeometry()) == s.tile) {
            if (result)
                return nullptr;
            result = t;
        }
    }
    return remaining.empty() ? result : nullptr;
}

QJsonObject place(KWin::Window *w, const Slot &s)
{
    if (w->isFullScreen() || w->isRequestedFullScreen() || w->isInteractiveMove() ||
        w->isInteractiveResize() || !w->output() || w->isDeleted())
        return {{"skip", "busy"}};
    auto *manager = VirtualDesktopManager::self();
    QList<VirtualDesktop *> desktops;
    for (const auto &id : s.desktops) {
        auto *d = manager->desktopForId(id);
        if (!d)
            return {{"skip", "desktop unavailable"}};
        desktops.append(d);
    }
    auto *desktop = desktops.value(0, manager->currentDesktop());
    auto *output = w->output();
    for (auto *candidate : workspace()->outputs())
        if (identity(candidate) == s.output)
            output = candidate;
    if (!workspace()->outputs().contains(output))
        return {{"skip", "output unavailable"}};
    const QRectF area = workspace()->clientArea(MaximizeArea, output, desktop);
    const auto frame = project(s.frame, s.area, area, w->minSize().expandedTo({1, 1}));
    if (!usable(frame))
        return {{"skip", "client constraints"}};

    // Resolve everything before touching the window. KWin rules still mediate the actual changes.
    auto *tile = compatible(workspace()->tileManager(output), desktop, s);
    if (auto *previous = w->requestedTile()) {
        // Release the old owner's membership as well as any unregistered pending resize.
        if (!previous->unmanage(w))
            w->requestTile(nullptr);
    }
    if (w->requestedMaximizeMode() != MaximizeRestore)
        w->maximize(MaximizeRestore);
    w->setDesktops(desktops);
    if (w->output() != output)
        w->sendToOutput(output);
    w->moveResize(frame);
    QRectF expected = frame;
    if (tile && tile->manage(w)) {
        // KWin rebuilds the requested tile from the desktop's membership on every switch.
        // A background Wayland client can defer resize acknowledgements. Leave its request
        // to KWin on desktop activation so a stale buffer cannot count as the final size.
        expected = tile->windowGeometry();
        w->setGeometryRestore(frame);
    } else if (tile) {
        return {{"skip", "tile rejected"}};
    } else if (s.maximize) {
        w->maximize(MaximizeMode(s.maximize), frame);
        if (s.maximize & MaximizeHorizontal) {
            expected.setX(area.x());
            expected.setWidth(area.width());
        }
        if (s.maximize & MaximizeVertical) {
            expected.setY(area.y());
            expected.setHeight(area.height());
        }
    }
    w->setMinimized(s.minimized);
    return {{"expected", rect(expected)},
            {"output", identity(output)},
            {"fallbackOutput", identity(output) != s.output},
            {"fallbackTile", !tile && (s.quick || s.tile.isValid())}};
}
} // namespace Restore
