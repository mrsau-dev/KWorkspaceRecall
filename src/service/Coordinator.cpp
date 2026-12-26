/** @file Coordinator.cpp
 * @brief Single-threaded session-bus helper. Owns policy, delayed matching, recovery and diagnostics.
 *
 * The compositor never waits for this process. Commands are returned only as responses
 * to fresh inventories. If this helper exits, the adapter has no independent restore loop.
 */
#include "ipc/Protocol.h"
#include "storage/History.h"
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusContext>
#include <QDBusReply>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>
#include <sys/stat.h>
#include <unistd.h>

namespace Restore
{
/// Return normalized, deduplicated settings on the helper thread. Ignore blank list entries.
static QJsonArray apps(const QStringList &values)
{
    QJsonArray list;
    for (const auto &value : values) {
        auto app = normalize(value);
        if (!app.isEmpty() && !list.contains(app))
            list.append(app);
    }
    return list;
}

/// Verify the observed desktop, display, state, tile association and visible geometry. Pure, no retry.
static QString verify(const Slot &s, const Slot &actual, const QJsonObject &observed)
{
    auto receipt = observed.value("receipt").toObject();
    if (receipt.contains("skip"))
        return receipt.value("skip").toString();
    if (receipt.isEmpty())
        return "pending";
    const bool tileFallback = receipt.value("fallbackTile").toBool();
    if (!tileFallback && (s.quick || s.tile.isValid()) && !observed.value("registered").toBool())
        return "tile membership pending";
    const bool tileOk = tileFallback ? (!actual.quick && !actual.tile.isValid())
                                     : (actual.quick == s.quick && actual.tile == s.tile);
    if (s.desktops != actual.desktops || actual.output != receipt.value("output").toString() ||
        s.minimized != actual.minimized || s.maximize != actual.maximize || !tileOk)
        return "client-constrained";
    if (observed.value("deferred").toBool())
        return "tile assigned on inactive desktop";
    if (!near(rectangle(observed.value("shown")), rectangle(receipt.value("expected"))))
        return "client-constrained";
    return tileFallback || receipt.value("fallbackOutput").toBool() ? "fallback verified"
                                                                    : "placement verified";
}

/// Service object. All exported slots and timers run on the helper thread. No slot lets an exception cross Qt.
class Coordinator final : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.KWorkspaceRecall1")
  public:
    /// Open private storage and protect the previous source before accepting any events. Throws on startup failure.
    explicit Coordinator(const QString &file) : history(file), source(history.source())
    {
        for (auto *timer : {&debounce, &ceiling, &deadline, &settle, &ready})
            timer->setSingleShot(true);
        ready.setTimerType(Qt::PreciseTimer);
        connect(&debounce, &QTimer::timeout, this, &Coordinator::flush);
        connect(&ceiling, &QTimer::timeout, this, &Coordinator::flush);
        connect(&deadline, &QTimer::timeout, this, &Coordinator::decide);
        connect(&settle, &QTimer::timeout, this, &Coordinator::finish);
        connect(&ready, &QTimer::timeout, this, &Coordinator::finish);
        connect(&periodic, &QTimer::timeout, this, &Coordinator::flush);
        periodic.start(600000);
        Reload();
    }
  Q_SIGNALS:
    /// Request a new complete inventory after a policy change, restart, or observation deadline.
    void Refresh();
  public Q_SLOTS:
    /// Reload local settings and invalidate the previous policy. A new automatic run needs a fresh session.
    void Reload() noexcept
    {
        resetReadiness();
        QSettings settings;
        auto salt = settings.value("Salt").toString();
        if (salt.isEmpty()) {
            salt = QUuid::createUuid().toString();
            settings.setValue("Salt", salt);
        }
        policy = {{"salt", salt},
                  {"exclude", apps(settings.value("Exclude").toStringList())},
                  {"hints", apps(settings.value("Hints").toStringList())}};
        delay = std::clamp(settings.value("WaitMs", 15000).toInt(), 500, 60000);
        automatic = settings.value("Automatic", false).toBool() && armed;
        suspended = settings.value("Suspended", false).toBool();
        policy["suspended"] = suspended;
        configured = false;
        Q_EMIT Refresh();
    }
    /// Stop all pending automatic commands immediately. Observation and recovery writes continue.
    void Pause() noexcept
    {
        automatic = false;
        requested = false;
        decideNow = false;
        deadline.stop();
        resetReadiness();
        manual.clear();
        QSettings().setValue("Automatic", false);
        Q_EMIT Refresh();
    }
    /// Request a bounded one-time restore on the helper thread. Reject observation-only and frozen sessions.
    bool RestoreNow() noexcept
    {
        if (!armed || frozen || !configured || !source.id || live.windows.empty())
            return false;
        resetReadiness();
        started = true;
        deadline.start(delay);
        requested = true;
        return true;
    }
    /// Reserve an explicit ambiguous pair. Reject incompatible apps, duplicates and already handled windows.
    bool Assign(const QString &handle, const QString &id) noexcept
    {
        if (!armed || frozen || !configured || !live.windows.contains(handle) ||
            !source.layout.windows.contains(id) ||
            live.windows.value(handle).app != source.layout.windows.value(id).app ||
            seen.value(handle).toObject().value("controlled").toBool() ||
            seen.value(handle).toObject().contains("receipt") || claims.values().contains(id) ||
            reasons.value(handle) != "ambiguous")
            return false;
        manual = {{handle, id}};
        Q_EMIT Refresh();
        return true;
    }
    /// Save the current complete inventory, including an explicitly empty layout. Return false on refusal or failure.
    bool SaveNow() noexcept
    {
        if (frozen || !configured || incomplete || live.names.isEmpty())
            return false;
        if (!write("manual", true))
            return false;
        try {
            source = history.source();
            claims.clear();
            shrinking = false;
            protectedSource = false;
            started = true;
            deadline.stop();
            resetReadiness();
            requested = false;
            decideNow = false;
            return true;
        } catch (...) {
            fault = true;
            return false;
        }
    }
    /// Pause, delete all revisions and clear in-memory diagnostics. Recording stays suspended until ResumeCapture.
    bool Forget() noexcept
    {
        Pause();
        suspended = true;
        QSettings().setValue("Suspended", true);
        try {
            history.clear();
            source = {};
            live = {};
            seen = {};
            reasons.clear();
            claims.clear();
            last = 0;
            lastTime.clear();
            QSettings().remove("Salt");
            Reload();
            return true;
        } catch (...) {
            fault = true;
            return false;
        }
    }
    /// Resume observation only after an explicit user request. Never enables placement.
    void ResumeCapture() noexcept
    {
        QSettings().setValue("Suspended", false);
        Reload();
    }
    /// Return a local report with application IDs, ephemeral handles, reasons and destinations. No title fingerprints.
    QString Status() const
    {
        QJsonObject rows, targets, names;
        for (auto [id, name] : live.names.asKeyValueRange())
            names[id] = name;
        for (auto [id, s] : live.windows.asKeyValueRange()) {
            auto obs = seen.value(id).toObject();
            rows[id] = QJsonObject{{"app", s.app},
                                   {"reason", reasons.value(id)},
                                   {"blocked", obs.value("blocked")},
                                   {"frame", rect(s.frame)},
                                   {"desktops", QJsonArray::fromStringList(s.desktops)}};
        }
        for (auto [id, s] : source.layout.windows.asKeyValueRange()) {
            if (policy.value("exclude").toArray().contains(s.app))
                continue;
            targets[id] = QJsonObject{{"app", s.app},
                                      {"desktops", QJsonArray::fromStringList(s.desktops)},
                                      {"frame", rect(s.frame)},
                                      {"claimed", claims.values().contains(id)}};
        }
        return QString::fromUtf8(wire({{"source", source.id},
                                       {"names", names},
                                       {"sourceTime", source.timestamp},
                                       {"last", last},
                                       {"lastTime", lastTime},
                                       {"frozen", frozen},
                                       {"suspended", suspended},
                                       {"armed", armed},
                                       {"automatic", automatic},
                                       {"configured", configured},
                                       {"error", fault},
                                       {"incomplete", incomplete},
                                       {"excluded", excluded},
                                       {"missing", missing},
                                       {"windows", rows},
                                       {"targets", targets},
                                       {"conflict", conflict},
                                       {"protected", protectedSource}}));
    }
    /**
     * @brief Authenticate the KWin sender and accept one monotonically numbered full inventory.
     * @param bytes Protocol 1 JSON, including live state and receipts.
     * @return Correlated policy and moves. Invalid or stale messages return an empty response.
     * @note Synchronous SQL is confined to this process. The compositor uses asyncCall.
     */
    QByteArray Inventory(const QByteArray &bytes) noexcept
    {
        try {
            if (!calledFromDBus())
                return {};
            auto owner = connection().interface()->serviceOwner("org.kde.KWin");
            if (!owner.isValid() || owner.value() != message().service())
                return {};
            const auto envelope = unpack(bytes);
            auto gen = envelope.value("generation").toString();
            auto serial = envelope.value("seq").toInteger();
            if (gen.isEmpty() || envelope.value("version") != 1 || serial <= 0)
                return {};
            if (gen != generation) {
                if (retired.contains(gen))
                    return {};
                retired.insert(generation);
                generation = gen;
                seq = 0;
                started = false;
                frozen = false;
                configured = false;
                deadline.stop();
                resetReadiness();
                settle.stop();
                debounce.stop();
                ceiling.stop();
                source = history.source();
                protectedSource = source.id != 0;
                live = {};
                claims.clear();
                reasons.clear();
                seen = {};
                manual.clear();
                decideNow = false;
                requested = false;
                shrinking = false;
            }
            if (serial <= seq)
                return {};
            seq = serial;
            QJsonObject reply{{"version", 1}, {"generation", gen}, {"seq", seq}, {"policy", policy}};
            if (suspended || !envelope.value("configured").toBool())
                return wire(reply);
            auto current = parse(wire(envelope.value("layout").toObject()));
            if (!current)
                return {};
            removeLogoutSurfaces(*current);
            auto observations = envelope.value("seen").toObject();
            for (auto [id, s] : current->windows.asKeyValueRange()) {
                if (!observations.contains(id) || policy.value("exclude").toArray().contains(s.app))
                    return wire(reply);
                if (!policy.value("hints").toArray().contains(s.app) && !s.hint.isEmpty())
                    return wire(reply);
            }
            if (frozen && !envelope.value("frozen").toBool() && protectedSource && !settle.isActive())
                started = false;
            if (frozen && envelope.value("frozen").toBool())
                return wire(reply);
            configured = true;
            excluded = envelope.value("excluded").toInt();
            unavailable = envelope.value("unavailable").toArray();
            connectedOutputs = envelope.value("outputs").toArray();
            incomplete = !unavailable.isEmpty();
            // A burst of disappearances is evidence of possible teardown. Never promote it automatically.
            if (live.windows.size() - current->windows.size() >= 2 ||
                (envelope.value("frozen").toBool() && current->windows.size() < live.windows.size()))
                shrinking = true;
            live = *current;
            seen = observations;
            frozen = envelope.value("frozen").toBool();
            if (frozen) {
                deadline.stop();
                resetReadiness();
                requested = false;
                decideNow = false;
                manual.clear();
                flush();
                return wire(reply);
            }
            if (!started && source.id && !live.windows.empty()) {
                started = true;
                deadline.start(delay);
            }
            reply["moves"] = plan();
            debounce.start(750);
            if (!ceiling.isActive())
                ceiling.start(5000);
            return wire(reply);
        } catch (...) {
            fault = true;
            return {};
        }
    }

  private:
    /// At the bounded deadline request a fresh inventory. A missing bridge cannot initiate a move.
    void decide() noexcept
    {
        decideNow = true;
        Q_EMIT Refresh();
    }
    /// Request a fresh sample for the stability check or the post-placement check. Never resize on a timer.
    void finish() noexcept
    {
        Q_EMIT Refresh();
    }
    /// Write the latest stable inventory on the helper thread. Expose storage errors without logging private rows.
    bool write(const QString &why, bool promote) noexcept
    {
        try {
            auto id = history.save(live, generation, why, promote);
            if (id != last)
                lastTime = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
            last = id;
            fault = false;
            return true;
        } catch (...) {
            fault = true;
            return false;
        }
    }
    /// Consolidate changes and preserve an approved source during ambiguity, mass close or startup.
    void flush() noexcept
    {
        debounce.stop();
        ceiling.stop();
        if (suspended || !configured || live.windows.empty())
            return;
        // Keep a separate candidate if a previously captured slot disappeared during startup.
        write(frozen ? "freeze" : "settled", !protectedSource && !shrinking && !incomplete);
    }
    /// Query KWin only before proposing a move. Block if the competing script is loaded or its state is unknown.
    bool conflictDetected() const
    {
        auto q = QDBusMessage::createMethodCall("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting",
                                                "isScriptLoaded");
        q << QStringLiteral("rememberwindowpositions");
        QDBusReply<bool> result = QDBusConnection::sessionBus().call(q, QDBus::Block, 300);
        return !result.isValid() || result.value();
    }
    /// Cancel the pending early decision and clear its identities. No input, I/O or failure result.
    void resetReadiness() noexcept
    {
        ready.stop();
        stablePairs.clear();
    }
    /**
     * @brief Allow a complete startup cohort to finish before the configured upper bound.
     * @param decisions Fresh one-to-one matches after user intervention and ambiguity checks.
     * @param eligible Saved destinations after exclusions, including the desktop and monitor identities.
     * @details Arm a short stability timer, or mark this fresh inventory for placement.
     * @note Incomplete, blocked or changing groups keep the original deadline. No window I/O here.
     */
    void checkReadiness(const Decisions &decisions, const Layout &eligible)
    {
        if (!deadline.isActive() || !(automatic || requested) || incomplete || fault ||
            eligible.windows.isEmpty() || decisions.pairs.size() != eligible.windows.size() ||
            !claims.isEmpty() || !manual.isEmpty()) {
            resetReadiness();
            return;
        }
        for (auto it = decisions.pairs.cbegin(); it != decisions.pairs.cend(); ++it) {
            const auto window = seen.value(it.key()).toObject();
            // Keep the full observation period for monitors that are still coming online.
            auto target = eligible.windows.value(it.value());
            if (window.value("blocked").toBool() || window.contains("receipt") ||
                !connectedOutputs.contains(target.output) || !resolveDesktops(target, eligible, live)) {
                resetReadiness();
                return;
            }
        }
        if (stablePairs != decisions.pairs) {
            stablePairs = decisions.pairs;
            // Leave time for launch placeholders or duplicate windows to change the match set.
            ready.start(750);
        } else if (!ready.isActive()) {
            // The timer only requested another inventory. Recheck the identities before consuming the deadline.
            deadline.stop();
            resetReadiness();
            decideNow = true;
        }
    }
    /// Compute one plan on the helper thread. No command is issued twice. Propagate allocation failures to Inventory.
    QJsonObject plan()
    {
        QSet<QString> controlled;
        for (auto i = seen.begin(); i != seen.end(); ++i)
            if (i.value().toObject().value("controlled").toBool())
                controlled.insert(i.key());
        Layout eligible = source.layout;
        for (auto i = eligible.windows.begin(); i != eligible.windows.end();) {
            if (policy.value("exclude").toArray().contains(i->app))
                i = eligible.windows.erase(i);
            else
                ++i;
        }
        auto decisions = match(eligible, live, controlled);
        missing = decisions.missingCount;
        checkReadiness(decisions, eligible);
        if ((decideNow && (automatic || requested)) || !manual.empty())
            conflict = conflictDetected();
        reasons = decisions.reasons;
        QJsonObject moves;
        int verified = 0;
        for (auto [id, actual] : live.windows.asKeyValueRange()) {
            auto obs = seen.value(id).toObject();
            if (controlled.contains(id))
                continue;
            if (obs.value("blocked").toBool()) {
                reasons[id] = "fullscreen or transition";
                continue;
            }
            // A receipt names the exact approved slot. Recomputing it from a mutable title
            // could certify a different window after an explicit manual assignment.
            auto receipt = obs.value("receipt").toObject();
            auto selected = receipt.isEmpty() ? manual.value(id, decisions.pairs.value(id))
                                              : receipt.value("slot").toString();
            if (selected.isEmpty() || !eligible.windows.contains(selected))
                continue;
            auto target = eligible.windows.value(selected);
            if (target.app != actual.app || !resolveDesktops(target, eligible, live)) {
                reasons[id] = "desktop or identity unavailable";
                continue;
            }
            if (obs.contains("receipt")) {
                claims[id] = selected;
                reasons[id] = verify(target, actual, obs);
                if (reasons[id] == "placement verified")
                    ++verified;
                continue;
            }
            if (claims.values().contains(selected) ||
                (!manual.contains(id) && manual.values().contains(selected))) {
                reasons[id] = "reserved";
                continue;
            }
            // Unknown windows block only their own group. A fullscreen client in one app
            // must not prevent stable windows of a different app from being restored.
            if (unavailable.contains(actual.app) || unavailable.contains(QString())) {
                reasons[id] = "identity pending";
                continue;
            }
            if (!fault && (manual.contains(id) || (decideNow && (automatic || requested)))) {
                if (conflict) {
                    reasons[id] = "blocked: competing script or unknown state";
                    continue;
                }
                moves[id] = QJsonObject{{"slot", selected}, {"target", encode(target)}};
                reasons[id] = "requested";
            } else
                reasons[id] = "dry run: " + decisions.reasons.value(id);
        }
        if (!moves.empty())
            settle.start(900);
        if (verified > 0 && verified == eligible.windows.size() && !incomplete && !settle.isActive())
            protectedSource = false;
        if (decideNow)
            requested = false;
        decideNow = false;
        manual.clear();
        return moves;
    }
    History history;                ///< Helper-thread SQLite owner.
    Revision source;                ///< Immutable login source until explicit manual replacement.
    Layout live;                    ///< Most recent complete enumeration.
    QString generation;             ///< Current KWin instance.
    QSet<QString> retired;          ///< Old generations rejected after reconnect.
    qint64 seq = 0;                 ///< Highest accepted event.
    qint64 last = 0;                ///< Most recent committed revision.
    QString lastTime;               ///< UTC save time for the diagnostics view.
    QJsonObject policy;             ///< Opt-in digests and exclusions.
    QJsonObject seen;               ///< Live-only control flags and placement receipts.
    QMap<QString, QString> reasons; ///< Per-window redacted report.
    QMap<QString, QString> claims;  ///< Handled live windows and their consumed saved slots.
    QMap<QString, QString> manual;  ///< Explicit review choices pending a fresh sample.
    QTimer debounce;                ///< 750 ms trailing edge.
    QTimer ceiling;                 ///< Five second maximum coalescing window.
    QTimer periodic;                ///< Ten minute integrity checkpoint, deduplicated by history.
    QTimer deadline;                ///< Bounded startup observation.
    QTimer ready;                   ///< Require 750 ms of stable, complete matches before an early attempt.
    QMap<QString, QString> stablePairs; ///< Candidate handle-to-slot identities for a fresh inventory check.
    QTimer settle;                      ///< One verification request after placement.
    int delay = 15000;                  ///< Configurable observation interval in milliseconds.
    int excluded = 0;                   ///< Filtered client count.
    int missing = 0;                    ///< Saved windows in absent application groups.
    const bool armed = qEnvironmentVariableIntValue("KWORKSPACERECALL_ARMED") == 1; ///< Second explicit gate.
    bool conflict = false;        ///< Competing placement script or indeterminate script state.
    bool automatic = false;       ///< Settings opt-in gated by the process environment.
    bool frozen = false;          ///< Ignore teardown after the first save notification.
    bool started = false;         ///< Start the observation period only once per generation.
    bool decideNow = false;       ///< Consume one deadline on the next fresh inventory.
    bool requested = false;       ///< User asked for one bounded restore.
    bool configured = false;      ///< Privacy handshake completed.
    QJsonArray unavailable;       ///< Groups whose placeholders lack a normal frame.
    QJsonArray connectedOutputs;  ///< Current monitor IDs for early placement. Never copied into saved slots.
    bool incomplete = false;      ///< At least one client has no ordinary geometry.
    bool protectedSource = false; ///< Keep tentative captures out of the next login source.
    bool shrinking = false;       ///< Burst close merits manual review.
    bool suspended = false;       ///< Forget stops subsequent automatic writes.
    bool fault = false;           ///< Most recent storage or protocol failure.
};
} // namespace Restore

/// Start the helper on the Qt main thread with the supplied process arguments. Return nonzero on unsafe storage or bus failure.
int main(int argc, char **argv)
{
    umask(0077);
    QCoreApplication app(argc, argv);
    app.setOrganizationName("KWorkspaceRecall");
    app.setApplicationName("Service");
    auto path = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + "/kworkspacerecall";
    struct stat st{};
    if (!QDir().mkpath(path) || lstat(path.toLocal8Bit().constData(), &st) != 0 || !S_ISDIR(st.st_mode) ||
        st.st_uid != geteuid() || (st.st_mode & 0077))
        return 2;
    try {
        auto bus = QDBusConnection::sessionBus();
        if (!bus.registerService(Restore::Service))
            return 3;
        Restore::Coordinator service(path + "/history.db");
        if (!bus.registerObject(Restore::Path, &service,
                                QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals))
            return 4;
        Q_EMIT service.Refresh();
        return app.exec();
    } catch (...) {
        qCritical("KWorkspaceRecall could not open its private history.");
        return 5;
    }
}
#include "Coordinator.moc"
