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
#include <QDeadlineTimer>
#include <QRegularExpression>
#include <QTimer>
#include <QUuid>
#include <effect/effecthandler.h>
#include <plugin.h>
#include <scripting/scripting.h>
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
        connect(workspace(), &Workspace::outputsChanged, this, &Bridge::refresh);
        connect(VirtualDesktopManager::self(), &VirtualDesktopManager::countChanged, this, &Bridge::refresh);
        connect(&watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, &Bridge::reconnect);
        QDBusConnection::sessionBus().connect(Service, Path, Api, "Refresh", this, SLOT(refresh()));
        QDBusConnection::sessionBus().connect(Service, Path, Api, "Review", this, SLOT(review(QString)));
        for (auto *w : workspace()->windows())
            watch(w);
        refresh();
    }
  private Q_SLOTS:
    /// Echo a one-time history request in a new inventory. A missing helper leaves windows untouched.
    void review(const QString &token)
    {
        refresh();
        reviewToken = token;
    }
    /// Revoke preapproved destinations and queue a fresh asynchronous handshake. No movement on failure.
    void refresh() noexcept
    {
        reviewToken.clear();
        arrivals = {};
        ++epoch;
        batch.start(0);
    }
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
        refresh();
    }
    /// Read the same normalized app ID for early and ordinary samples. An unknown class yields no match.
    static QString application(Window *w)
    {
        const auto id = normalize(w->desktopFileName());
        return id.isEmpty() ? normalize(w->resourceClass()) : id;
    }
    /// Consume a one-use login destination in windowAdded, before returning to the compositor.
    /// Require an ordinary client, an exact app and role, no live rival and a current deadline.
    /// On uncertainty leave placement to the helper. Never wait for D-Bus or application replies here.
    void arrive(Window *w)
    {
        if (arrivals.isEmpty() || clients.size() > MaxWindows || !armed || !effects ||
            effects->sessionState() != SessionState::Normal ||
            QDeadlineTimer::current(Qt::PreciseTimer).deadline() >= until)
            return;
        const auto app = application(w);
        const auto command = arrivals.take(app).toObject();
        const auto id = command.value("slot").toString();
        if (id.isEmpty() || consumed.contains(id) || !Scripting::self() ||
            Scripting::self()->isScriptLoaded(QStringLiteral("rememberwindowpositions")))
            return;
        for (auto it = clients.cbegin(); it != clients.cend(); ++it) {
            if (it.key() == w)
                continue;
            const auto other = application(it.key());
            if (other.isEmpty() || other == app)
                return;
        }
        const auto target = decode(command.value("target").toObject());
        QJsonObject observation;
        const auto current = sample(w, app, {}, observation);
        // A client already on the correct desktop can settle before its first resize.
        if (!target || !current || target->app != app || current->role != target->role ||
            current->desktops == target->desktops || !outputIds().contains(target->output))
            return;
        const auto handle = clients.value(w);
        consumed.insert(id);
        applying = w;
        auto receipt = place(w, *target);
        applying = nullptr;
        receipt["slot"] = id;
        receipt["instant"] = true;
        if (clients.contains(w))
            receipts[handle] = receipt;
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
        try {
            arrive(w);
        } catch (...) {
            applying = nullptr;
        }
        dirty();
    }
    /// Remember manual activity for this handle until close. Ignore synchronous signals from our own move.
    void intervention() noexcept
    {
        auto *w = qobject_cast<Window *>(sender());
        if (w && clients.contains(w) && applying != w) {
            controlled.insert(clients.value(w));
            ++gestures[clients.value(w)];
        }
        dirty();
    }
    /// Remove every reference to the closed client before the next event-loop turn.
    void forget(Window *w) noexcept
    {
        const auto id = clients.take(w);
        cache.remove(id);
        receipts.remove(id);
        controlled.remove(id);
        gestures.remove(id);
        dirty();
    }
    /// Forward session transitions without waiting for the normal debounce or any storage response.
    void sessionChanged() noexcept
    {
        reviewToken.clear();
        arrivals = {};
        ++epoch;
        batch.stop();
        publish();
    }
    /// Hash a bounded identifier with the account salt. Returns lowercase hex without retaining the input.
    QString digest(const QString &text) const
    {
        return QString::fromLatin1(
            QCryptographicHash::hash(policy.value("salt").toString().toUtf8() + text.toUtf8(),
                                     QCryptographicHash::Sha256)
                .toHex());
    }
    /// Add non-generic instance evidence and consented title digests to an ordinary sample.
    /// Skip empty, generic or overly fragmented titles. No raw captions leave this callback.
    void identify(Window *w, Slot &s) const
    {
        const auto instance = w->resourceName().trimmed();
        if (!instance.isEmpty() && instance.size() <= 128 && instance != w->resourceClass() &&
            normalize(instance) != s.app)
            s.instance = digest("instance:" + s.app + ":" + instance);
        if (!policy.value("hints").toArray().contains(s.app))
            return;
        const auto caption = w->captionNormal().left(1024).simplified().toCaseFolded();
        if (caption.isEmpty() || caption == s.app || s.app.endsWith("." + caption))
            return;
        s.hint = digest(caption);
        static const QRegularExpression separator(QStringLiteral(" [-–—|·] "));
        const auto components = caption.split(separator, Qt::SkipEmptyParts);
        if (components.size() < 2 || components.size() > 8)
            return;
        for (const auto &part : components) {
            if (part.size() < 3 || part == s.app || s.app.endsWith("." + part))
                continue;
            const auto hash = digest("part:" + s.app + ":" + part);
            if (!s.parts.contains(hash))
                s.parts.append(hash);
        }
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
                auto app = application(w);
                if (policy.value("exclude").toArray().contains(app)) {
                    ++excluded;
                    cache.remove(id);
                    continue;
                }
                const auto previous =
                    cache.contains(id) ? std::optional<Slot>(cache.value(id)) : std::nullopt;
                QJsonObject observation;
                auto slot = sample(w, app, previous, observation);
                if (slot) {
                    identify(w, *slot);
                    cache[id] = *slot;
                }
                // Revocation also applies to the cached pre-fullscreen frame.
                if (cache.contains(id) && !policy.value("hints").toArray().contains(app)) {
                    cache[id].hint.clear();
                    cache[id].parts.clear();
                }
                if (!cache.contains(id) || cache.value(id).app != app) {
                    if (!unavailable.contains(app))
                        unavailable.append(app);
                    continue;
                }
                current.windows[id] = cache.value(id);
                observation["controlled"] = controlled.contains(id);
                observation["gesture"] = gestures.value(id);
                observation["blocked"] = !slot.has_value();
                observation["shown"] = rect(w->frameGeometry());
                observation["receipt"] = receipts.value(id);
                observed[id] = observation;
            }
        }
        return {{"version", 1},
                {"generation", generation},
                {"seq", epoch},
                {"review", reviewToken},
                {"consumed", QJsonArray::fromStringList(consumed.values())},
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
    /// Consume only the latest correlated reply. Only confirmed history requests can replace old receipts.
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
                refresh();
                return;
            }
            if (!armed || !effects || effects->sessionState() != SessionState::Normal)
                return;
            arrivals = response.value("arrivals").toObject();
            until = response.value("until").toInteger();
            auto moves = response.value("moves").toObject();
            for (auto i = moves.begin(); i != moves.end(); ++i) {
                const auto id = i.key();
                auto *w = clients.key(id, nullptr);
                auto command = i.value().toObject();
                auto target = decode(command.value("target").toObject());
                if (command.value("slot").toString().isEmpty())
                    continue;
                const bool history = command.contains("review");
                if (history && (reviewToken.isEmpty() || command.value("review") != reviewToken ||
                                command.value("gesture").toInteger(-1) != gestures.value(id)))
                    continue;
                if (!w || !target || (!history && (controlled.contains(id) || receipts.contains(id))) ||
                    !cache.contains(id) || cache.value(id).app != target->app)
                    continue;
                applying = w;
                auto receipt = place(w, *target);
                receipt["slot"] = command.value("slot");
                if (history) {
                    receipt["review"] = reviewToken;
                    controlled.remove(id);
                }
                applying = nullptr;
                if (clients.contains(w))
                    receipts[id] = receipt;
            }
            reviewToken.clear();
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
    QMap<QString, qint64> gestures;  ///< Per-handle intervention counter, including repeated manual moves.
    QString reviewToken;             ///< Explicit one-shot exception for a confirmed history restore only.
    QJsonObject receipts;            ///< One attempt per live handle, including rejections.
    QJsonObject policy;              ///< Helper-provided privacy rules.
    QJsonObject arrivals;            ///< Login-only destinations revoked on refresh and helper disconnect.
    QSet<QString> consumed;          ///< Retain early claims even if a client closes before its first sample.
    qint64 until = 0;                ///< Absolute monotonic milliseconds, shared across local Qt processes.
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
