/** @file Bridge.cpp
 * @brief KWin adapter. Only the helper owns durable data and decides which identities match.
 *
 * All callbacks run on the compositor thread. A dirty epoch invalidates outstanding
 * replies immediately, even before the coalescing timer sends the next inventory.
 */
#include "Placement.h"
#include "ipc/Protocol.h"
#include <QCryptographicHash>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QTimer>
#include <QUuid>
#include <effect/effecthandler.h>
#include <plugin.h>
#include <virtualdesktops.h>
#include <window.h>
#include <workspace.h>

namespace Restore
{
using namespace KWin;

/// Small compositor-side cache. No database, file access or synchronous D-Bus calls.
class Bridge final : public Plugin
{
    Q_OBJECT
  public:
    /// Subscribe on the compositor thread and enumerate already mapped clients. Missing helper leaves placement inert.
    Bridge()
    {
        batch.setSingleShot(true);
        connect(&batch, &QTimer::timeout, this, &Bridge::publish);
        connect(workspace(), &Workspace::windowAdded, this, &Bridge::watch);
        connect(workspace(), &Workspace::windowRemoved, this, &Bridge::forget);
        connect(workspace(), &Workspace::outputsChanged, this, &Bridge::dirty);
        connect(VirtualDesktopManager::self(), &VirtualDesktopManager::countChanged, this, &Bridge::dirty);
        connect(&watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, &Bridge::reconnect);
        QDBusConnection::sessionBus().connect(Service, Path, Api, "Refresh", this, SLOT(dirty()));
        for (auto *w : workspace()->windows())
            watch(w);
        dirty();
    }
  private Q_SLOTS:
    /// Invalidate older plans immediately. Coalesce normal changes without starving a continuous drag.
    void dirty() noexcept
    {
        ++epoch;
        if (!batch.isActive())
            batch.start(75);
    }

  private:
    /// Drop policy and invalidate outstanding replies when the helper's unique bus owner changes.
    void reconnect() noexcept
    {
        policy = {};
        dirty();
    }
    /// Track normal clients only. Sender/context destruction disconnects all callbacks automatically.
    void watch(Window *w) noexcept
    {
        if (!w->isNormalWindow() || w->isTransient() || clients.contains(w))
            return;
        clients.insert(w, w->internalId().toString(QUuid::WithoutBraces));
        connect(w, &Window::frameGeometryChanged, this, &Bridge::dirty);
        connect(w, &Window::fullScreenChanged, this, &Bridge::dirty);
        connect(w, &Window::maximizedChanged, this, &Bridge::dirty);
        connect(w, &Window::minimizedChanged, this, &Bridge::dirty);
        connect(w, &Window::tileChanged, this, &Bridge::dirty);
        connect(w, &Window::outputChanged, this, &Bridge::dirty);
        connect(w, &Window::windowRoleChanged, this, &Bridge::dirty);
        connect(w, &Window::windowClassChanged, this, &Bridge::dirty);
        connect(w, &Window::desktopFileNameChanged, this, &Bridge::dirty);
        connect(w, &Window::captionNormalChanged, this, &Bridge::dirty);
        // Even a gesture before the first ordinary sample must veto a later automatic move.
        connect(w, &Window::interactiveMoveResizeStarted, this, &Bridge::intervention);
        connect(w, &Window::desktopsChanged, this, &Bridge::intervention);
        dirty();
    }
    /// Remember manual activity for this handle until close. Ignore synchronous signals from our own move.
    void intervention() noexcept
    {
        auto *w = qobject_cast<Window *>(sender());
        if (w && clients.contains(w) && applying != w)
            controlled.insert(clients.value(w));
        dirty();
    }
    /// Remove every reference to the closed client before the next event-loop turn.
    void forget(Window *w) noexcept
    {
        const auto id = clients.take(w);
        cache.remove(id);
        receipts.remove(id);
        controlled.remove(id);
        dirty();
    }
    /// Forward session transitions without waiting for the normal debounce or any storage response.
    void sessionChanged() noexcept
    {
        ++epoch;
        batch.stop();
        publish();
    }
    /// Return a bounded salted title fingerprint only for approved applications. Empty titles offer no evidence.
    QString digest(Window *w, const QString &app) const
    {
        if (!policy.value("hints").toArray().contains(app))
            return {};
        auto caption = w->captionNormal().left(1024).simplified().toCaseFolded();
        if (caption.isEmpty() || caption == app || app.endsWith("." + caption))
            return {};
        return QString::fromLatin1(
            QCryptographicHash::hash(policy.value("salt").toString().toUtf8() + caption.toUtf8(),
                                     QCryptographicHash::Sha256)
                .toHex());
    }
    /// Build a fresh complete inventory. Entries with unknown restore geometry block promotion.
    QJsonObject inventory()
    {
        Layout current;
        QJsonObject observed;
        int excluded = 0;
        QJsonArray unavailable;
        for (auto *d : VirtualDesktopManager::self()->desktops())
            current.names[d->id()] = d->name();
        if (!policy.isEmpty() && !policy.value("suspended").toBool()) {
            for (auto [w, id] : clients.asKeyValueRange()) {
                if (w->isDeleted() || !w->isNormalWindow() || w->isTransient())
                    continue;
                auto app = normalize(w->desktopFileName());
                if (app.isEmpty())
                    app = normalize(w->resourceClass());
                if (policy.value("exclude").toArray().contains(app)) {
                    ++excluded;
                    cache.remove(id);
                    continue;
                }
                const auto hint = digest(w, app);
                const auto previous =
                    cache.contains(id) ? std::optional<Slot>(cache.value(id)) : std::nullopt;
                QJsonObject observation;
                const auto slot = sample(w, app, hint, previous, observation);
                if (slot)
                    cache[id] = *slot;
                // Revocation also applies to the cached pre-fullscreen frame.
                if (cache.contains(id) && !policy.value("hints").toArray().contains(app))
                    cache[id].hint.clear();
                if (!cache.contains(id) || cache.value(id).app != app) {
                    if (!unavailable.contains(app))
                        unavailable.append(app);
                    continue;
                }
                current.windows[id] = cache.value(id);
                observation["controlled"] = controlled.contains(id);
                observation["blocked"] = !slot.has_value();
                observation["shown"] = rect(w->frameGeometry());
                observation["receipt"] = receipts.value(id);
                observed[id] = observation;
            }
        }
        return {{"version", 1},
                {"generation", generation},
                {"seq", epoch},
                {"layout", unpack(serialize(current))},
                {"outputs", outputIds()},
                {"seen", observed},
                {"excluded", excluded},
                {"unavailable", unavailable},
                {"frozen", effects && effects->sessionState() != SessionState::Normal},
                {"armed", armed},
                {"configured", !policy.isEmpty()}};
    }
    /// Send one asynchronous request on the compositor thread. Failure drops the batch and never moves a window.
    void publish() noexcept
    {
        try {
            if (!listening && effects) {
                connect(effects, &EffectsHandler::sessionStateChanged, this, &Bridge::sessionChanged);
                listening = true;
            }
            if (clients.size() > MaxWindows)
                return;
            auto request = QDBusMessage::createMethodCall(Service, Path, Api, "Inventory");
            request.setAutoStartService(false);
            request << wire(inventory());
            auto *pending =
                new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(request, 1200), this);
            connect(pending, &QDBusPendingCallWatcher::finished, this, &Bridge::reply);
        } catch (...) {
            applying = nullptr;
        }
    }
    /// Consume only the latest correlated reply. A closed, excluded, controlled or completed handle is never moved.
    void reply(QDBusPendingCallWatcher *pending) noexcept
    {
        pending->deleteLater();
        try {
            QDBusPendingReply<QByteArray> answer = *pending;
            if (answer.isError())
                return;
            const auto response = unpack(answer.value());
            if (response.value("generation") != generation || response.value("seq").toInteger() != epoch ||
                response.value("version") != 1)
                return;
            const auto config = response.value("policy").toObject();
            if (config != policy) {
                policy = config;
                if (policy.value("suspended").toBool()) {
                    cache.clear();
                    receipts = {};
                }
                dirty();
                return;
            }
            if (!armed || !effects || effects->sessionState() != SessionState::Normal)
                return;
            auto moves = response.value("moves").toObject();
            for (auto i = moves.begin(); i != moves.end(); ++i) {
                const auto id = i.key();
                auto *w = clients.key(id, nullptr);
                auto command = i.value().toObject();
                auto target = decode(command.value("target").toObject());
                if (command.value("slot").toString().isEmpty())
                    continue;
                if (!w || !target || controlled.contains(id) || receipts.contains(id) ||
                    !cache.contains(id) || cache.value(id).app != target->app)
                    continue;
                applying = w;
                auto receipt = place(w, *target);
                receipt["slot"] = command.value("slot");
                applying = nullptr;
                if (clients.contains(w))
                    receipts[id] = receipt;
            }
            if (!moves.empty())
                dirty();
        } catch (...) {
            applying = nullptr;
        }
    }
    const bool armed =
        qEnvironmentVariableIntValue("KWORKSPACERECALL_ARMED") == 1; ///< Explicit compositor-side gate.
    const QString generation =
        QUuid::createUuid().toString(QUuid::WithoutBraces); ///< Random per adapter lifetime.
    qint64 epoch = 0; ///< Last observed event sequence and request correlation number.
    QTimer batch;     ///< Bounded inventory coalescer.
    QDBusServiceWatcher watcher{Service, QDBusConnection::sessionBus(),
                                QDBusServiceWatcher::WatchForOwnerChange}; ///< Detect restarts.
    QMap<Window *, QString> clients; ///< Borrowed pointers removed synchronously on windowRemoved.
    QMap<QString, Slot> cache;       ///< Last ordinary placement, independent for each client.
    QSet<QString> controlled;        ///< Handles protected by manual intervention.
    QJsonObject receipts;            ///< One attempt per live handle, including rejections.
    QJsonObject policy;              ///< Helper-provided privacy rules.
    Window *applying = nullptr;      ///< Guard against interpreting our own signals as user input.
    bool listening = false;          ///< Effects may initialize after the plugin factory.
};

/// ABI-specific loader. KWin ignores the module unless explicitly enabled.
class Factory final : public PluginFactory
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PluginFactory_iid FILE "plugin.json")
    Q_INTERFACES(KWin::PluginFactory)
  public:
    /// Construct a compositor-owned bridge, returning null if initialization throws.
    std::unique_ptr<Plugin> create() const override
    {
        try {
            return std::make_unique<Bridge>();
        } catch (...) {
            return {};
        }
    }
};
} // namespace Restore
#include "Bridge.moc"
