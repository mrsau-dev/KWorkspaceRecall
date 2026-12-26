/** @file Coordinator.cpp
 * @brief Single-threaded session-bus helper. Owns policy, delayed matching, recovery and diagnostics.
 *
 * The compositor never waits for this process. Commands are returned only as responses
 * to fresh inventories. If this helper exits, the adapter has no independent restore loop.
 */
#include "LoginRetry.h"
#include "Readiness.h"
#include "ipc/Protocol.h"
#include "storage/History.h"
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusContext>
#include <QDBusReply>
#include <QDeadlineTimer>
#include <QDir>
#include <QElapsedTimer>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>
#include <algorithm>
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
        for (auto *timer : {&deadline, &settle, &ready})
            timer->setSingleShot(true);
        clock.start();
        ready.setTimerType(Qt::PreciseTimer);
        connect(&deadline, &QTimer::timeout, this, &Coordinator::decide);
        connect(&settle, &QTimer::timeout, this, &Coordinator::finish);
        connect(&ready, &QTimer::timeout, this, &Coordinator::finish);
        connect(&retry, &LoginRetry::refresh, this, &Coordinator::finish);
        last = source.id;
        lastTime = source.timestamp;
        Reload();
    }
  Q_SIGNALS:
    /// Request a new complete inventory after a policy change, restart, or observation deadline.
    void Refresh();
    /// Ask the bridge to echo a unique token in a fresh sample for an explicit history action.
    void Review(const QString &token);
  public Q_SLOTS:
    /// Reload local settings and invalidate the previous policy. A new automatic run needs a fresh session.
    void Reload() noexcept
    {
        review = {};
        reviewed.clear();
        retry.cancel();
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
        automatic = settings.value("Automatic", true).toBool() && armed;
        retryEnabled = settings.value("RetryFailedLaunches", true).toBool();
        launchApps = apps(settings.value("LaunchApps").toStringList());
        saveOnExit = settings.value("SaveOnExit", true).toBool();
        suspended = settings.value("Suspended", false).toBool();
        policy["suspended"] = suspended;
        configured = false;
        Q_EMIT Refresh();
    }
    /// Stop pending placement immediately. Keep the independent logout preference intact.
    void Pause() noexcept
    {
        review = {};
        retry.cancel();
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
        review = {};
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
            seen.value(handle).toObject().contains("receipt") || claims.contains(id) ||
            reasons.value(handle) != "ambiguous")
            return false;
        manual = {{handle, id}};
        Q_EMIT Refresh();
        return true;
    }
    /// Save the current complete inventory, including an explicitly empty layout. Return false on refusal or failure.
    bool SaveNow() noexcept
    {
        if (frozen || suspended || !configured || incomplete || live.names.isEmpty())
            return false;
        if (!write("manual"))
            return false;
        review = {};
        retry.cancel();
        try {
            source = history.source();
            Q_EMIT Refresh();
            claims.clear();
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
            exitRevision = 0;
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
    /// Read a newest-first history preview, filtered by current exclusions. Return only dates,
    /// save types, application IDs and desktop names. Empty output indicates an SQL error.
    QString Layouts() noexcept
    {
        try {
            QJsonArray rows;
            for (const auto &revision : history.recent()) {
                QJsonArray windows;
                for (const auto &slot : revision.layout.windows) {
                    if (policy.value("exclude").toArray().contains(slot.app))
                        continue;
                    QStringList names;
                    for (const auto &id : slot.desktops)
                        names.append(revision.layout.names.value(id, id));
                    windows.append(
                        QJsonObject{{"app", slot.app}, {"desktops", QJsonArray::fromStringList(names)}});
                }
                rows.append(QJsonObject{{"id", revision.id},
                                        {"time", revision.timestamp},
                                        {"reason", revision.reason},
                                        {"windows", windows}});
            }
            return QString::fromUtf8(wire({{"layouts", rows}}));
        } catch (...) {
            fault = true;
            return {};
        }
    }
    /// Request a one-time restore of the selected promoted revision. Only already open, matched
    /// clients qualify. Return false for stale IDs, unavailable sessions, conflicts or storage errors.
    /// A successful request cancels login work but never writes history or starts applications.
    bool RestoreRevision(qlonglong id) noexcept
    {
        if (!armed || !configured || frozen || suspended || fault || live.windows.isEmpty() || id <= 0)
            return false;
        try {
            for (const auto &revision : history.recent()) {
                if (revision.id != id)
                    continue;
                const auto choices = historyChoices(revision.layout);
                if (choices.isEmpty() || conflictDetected())
                    return false;
                retry.cancel();
                deadline.stop();
                settle.stop();
                resetReadiness();
                manual.clear();
                decideNow = requested = false;
                started = true;
                review = {QUuid::createUuid().toString(QUuid::WithoutBraces), revision.layout, choices,
                          clock.elapsed() + 2000};
                Q_EMIT Review(review.token);
                return true;
            }
        } catch (...) {
            fault = true;
        }
        return false;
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
                                      {"claimed", claims.contains(id)}};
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
                                       {"saveOnExit", saveOnExit},
                                       {"retryFailedLaunches", retryEnabled},
                                       {"retryCount", retry.count()},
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
                review = {};
                reviewed.clear();
                seq = 0;
                frozen = false;
                configured = false;
                deadline.stop();
                resetReadiness();
                settle.stop();
                source = history.source();
                // Restarting the helper after a save in this same KWin session is not a login.
                // Only a new bridge may automatically replay that layout. Manual restore remains available.
                started = source.generation == gen;
                const bool login =
                    automatic && !suspended && !started && source.id && envelope.value("armed").toBool();
                QJsonArray approved;
                for (const auto &slot : source.layout.windows)
                    if (login && launchApps.contains(slot.app) && !approved.contains(slot.app) &&
                        !policy.value("exclude").toArray().contains(slot.app))
                        approved.append(slot.app);
                retry.begin(login && retryEnabled, approved);
                last = source.id;
                lastTime = source.timestamp;
                exitRevision = 0;
                protectedSource = source.id != 0 && !started;
                live = {};
                claims.clear();
                reasons.clear();
                seen = {};
                manual.clear();
                decideNow = false;
                requested = false;
            }
            if (serial <= seq)
                return {};
            seq = serial;
            QJsonObject reply{{"version", 1}, {"generation", gen}, {"seq", seq}, {"policy", policy}};
            const bool ending = envelope.value("frozen").toBool();
            // Normal after a freeze in the same compositor means Plasma cancelled the exit.
            if (frozen && !ending)
                cancelExit();
            if (suspended || !envelope.value("configured").toBool() || frozen)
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
            configured = true;
            excluded = envelope.value("excluded").toInt();
            unavailable = envelope.value("unavailable").toArray();
            connectedOutputs = envelope.value("outputs").toArray();
            incomplete = !unavailable.isEmpty();
            live = *current;
            seen = observations;
            // Drop old verification targets as soon as the corresponding clients disappear.
            reviewed.removeIf([this](auto it) { return !live.windows.contains(it.key()); });
            if (ending) {
                beginExit();
                return wire(reply);
            }
            if (!review.token.isEmpty()) {
                if (clock.elapsed() > review.expires)
                    review = {};
                else if (envelope.value("review") == review.token) {
                    reply["moves"] = reviewMoves();
                    review = {};
                    return wire(reply);
                }
            }
            if (!envelope.value("armed").toBool())
                retry.cancel();
            retry.observe(live, unavailable);
            for (const auto &id : envelope.value("consumed").toArray())
                if (source.layout.windows.contains(id.toString()))
                    claims.insert(id.toString());
            if (!started && source.id && !live.windows.empty()) {
                started = true;
                deadline.start(delay);
            }
            reply["moves"] = plan();
            if (automatic && !requested && !fault && source.id && (!started || deadline.isActive()) &&
                envelope.value("armed").toBool() && !unavailable.contains(QString())) {
                // Before the first client, bound each approval by the observation period.
                // Subsequent replies cannot extend a running deadline.
                const int remaining = started ? deadline.remainingTime() : delay;
                reply["until"] = QDeadlineTimer(remaining, Qt::PreciseTimer).deadline();
                reply["arrivals"] = arrivals();
            }
            return wire(reply);
        } catch (...) {
            fault = true;
            return {};
        }
    }

  private:
    /// Bind a confirmation to its original live handles, identities and manual intervention counters.
    struct ReviewRequest {
        QString token; ///< Unique correlation value echoed only by the bridge that received the request.
        Layout layout; ///< Selected historical layout, independent of the current login source.
        QJsonObject choices; ///< Initially eligible handles and their saved destinations.
        qint64 expires =
            0; ///< Monotonic deadline in milliseconds. Stalled requests expire after two seconds.
    };
    /// Compute complete history commands for the current inventory without moving windows.
    /// Skip missing apps, incompatible desktops, blocked handles and unknown or ambiguous groups.
    QJsonObject historyChoices(const Layout &layout) const
    {
        QJsonObject result;
        if (unavailable.contains(QString()))
            return result;
        const auto decisions = match(layout, live);
        for (auto [handle, id] : decisions.pairs.asKeyValueRange()) {
            auto slot = layout.windows.value(id);
            auto obs = seen.value(handle).toObject();
            if (!obs.contains("gesture") || obs.value("blocked").toBool() || unavailable.contains(slot.app) ||
                policy.value("exclude").toArray().contains(slot.app) || !resolveDesktops(slot, layout, live))
                continue;
            result[handle] =
                QJsonObject{{"slot", id}, {"target", encode(slot)}, {"gesture", obs.value("gesture")}};
        }
        return result;
    }
    /// Revalidate the confirmed choices once against a token-correlated fresh inventory.
    /// Return only unchanged pairs. Conflicts, user moves and disappearing clients veto placement.
    QJsonObject reviewMoves()
    {
        QJsonObject moves;
        conflict = conflictDetected();
        if (fault || conflict)
            return moves;
        const auto current = historyChoices(review.layout);
        for (auto i = current.constBegin(); i != current.constEnd(); ++i) {
            if (review.choices.value(i.key()) != i.value())
                continue;
            auto command = i.value().toObject();
            command["review"] = review.token;
            moves[i.key()] = command;
            reviewed[i.key()] = command;
            reasons[i.key()] = "requested";
        }
        if (!moves.isEmpty())
            settle.start(900);
        return moves;
    }
    /// Return one-use destinations for absent singletons on the helper thread. Skip uncertain identities,
    /// claimed slots, unresolved outputs and desktops. No I/O. KWin checks live script state on use.
    QJsonObject arrivals() const
    {
        QMap<QString, int> groups;
        for (const auto &s : source.layout.windows)
            ++groups[s.app];
        for (const auto &w : live.windows)
            ++groups[w.app];
        QJsonObject result;
        for (auto [id, s] : source.layout.windows.asKeyValueRange()) {
            auto target = s;
            if (groups.value(s.app) != 1 || claims.contains(id) || unavailable.contains(s.app) ||
                policy.value("exclude").toArray().contains(s.app) ||
                policy.value("hints").toArray().contains(s.app) || !s.hint.isEmpty() || !s.key.isEmpty() ||
                !connectedOutputs.contains(s.output) || !resolveDesktops(target, source.layout, live))
                continue;
            result[s.app] = QJsonObject{{"slot", id}, {"target", encode(target)}};
        }
        return result;
    }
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
    /// Promote the current inventory for a manual save or exit. Return false and flag storage failures.
    bool write(const QString &why) noexcept
    {
        try {
            auto id = history.save(live, generation, why, true);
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
    /**
     * @brief Freeze the first validated exit inventory and stop placement on the helper thread.
     * @details Uses live state only. A disabled, empty or incomplete capture retains the previous
     * source. A storage failure sets fault. The asynchronous bridge never waits for this write.
     */
    void beginExit() noexcept
    {
        review = {};
        retry.cancel();
        frozen = true;
        deadline.stop();
        settle.stop();
        resetReadiness();
        requested = false;
        decideNow = false;
        manual.clear();
        if (!saveOnExit || suspended || incomplete || live.names.isEmpty() || live.windows.isEmpty())
            return;
        // Whether a window was manually moved or restored earlier has no bearing on its exit position.
        // History can reuse a matching manual save. That pre-existing row must survive cancellation.
        if (write("exit") && last != source.id)
            exitRevision = last;
    }
    /**
     * @brief Resume normal observation after a cancelled session end.
     * @details Uses this generation's pending revision only. Restore the saved status without
     * rearming placement. SQL failures propagate to Inventory, leaving the session frozen for retry.
     */
    void cancelExit()
    {
        if (exitRevision)
            history.cancelExit(exitRevision, generation);
        exitRevision = 0;
        last = source.id;
        lastTime = source.timestamp;
        frozen = false;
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
    /// Cancel every early check and forget observed identities. No input, I/O or failure result.
    void resetReadiness() noexcept
    {
        ready.stop();
        readiness = {};
    }
    /**
     * @brief Schedule the earliest independent app check without extending the startup deadline.
     * @param decisions Fresh one-to-one matches after user intervention and ambiguity checks.
     * @param eligible Saved destinations after exclusions.
     * @return Stable handles for this inventory only. A fault, unknown app or inactive observation
     * clears pending checks and returns no handles. Never sends a placement command.
     */
    QSet<QString> earlyMatches(const Decisions &decisions, const Layout &eligible)
    {
        if (!deadline.isActive() || !(automatic || requested) || fault || unavailable.contains(QString())) {
            resetReadiness();
            return {};
        }
        QMap<QString, QString> candidates;
        for (auto [handle, id] : decisions.pairs.asKeyValueRange()) {
            const auto window = seen.value(handle).toObject();
            auto target = eligible.windows.value(id);
            // Delay only the affected app while its monitor, desktop or ordinary frame is missing.
            if (window.value("blocked").toBool() || window.contains("receipt") ||
                unavailable.contains(target.app) || claims.contains(id) || manual.contains(handle) ||
                manual.values().contains(id) || !connectedOutputs.contains(target.output) ||
                !resolveDesktops(target, eligible, live))
                continue;
            candidates.insert(handle, id);
        }
        const auto result = readiness.update(eligible, live, candidates, clock.elapsed());
        if (result.nextMs)
            ready.start(result.nextMs);
        else
            ready.stop();
        return result.handles;
    }
    /// Compute one plan on the helper thread. No command is issued twice. Propagate allocation failures to Inventory.
    QJsonObject plan()
    {
        QSet<QString> controlled;
        for (auto i = seen.constBegin(); i != seen.constEnd(); ++i) {
            const auto observation = i.value().toObject();
            if (observation.value("controlled").toBool())
                controlled.insert(i.key());
            // Reserve prior attempts before considering any new window. A later manual move
            // or fullscreen transition must never free the destination for another client.
            const auto receipt = observation.value("receipt").toObject();
            const auto slot = receipt.value("slot").toString();
            if (!receipt.contains("review") && source.layout.windows.contains(slot))
                claims.insert(slot);
        }
        Layout eligible = source.layout;
        for (auto i = eligible.windows.begin(); i != eligible.windows.end();) {
            if (policy.value("exclude").toArray().contains(i->app))
                i = eligible.windows.erase(i);
            else
                ++i;
        }
        auto decisions = match(eligible, live, controlled);
        missing = decisions.missingCount;
        const auto early = earlyMatches(decisions, eligible);
        // A delayed recovery may place only the applications we actually relaunched. Existing
        // windows keep their original deadline and the bridge's one-attempt receipt protection.
        auto late = retry.lateMatches(decisions.pairs, live);
        for (auto it = late.begin(); it != late.end();) {
            if (seen.value(*it).toObject().contains("receipt"))
                it = late.erase(it);
            else
                ++it;
        }
        if ((decideNow && (automatic || requested)) || !early.isEmpty() || !manual.empty() ||
            retry.pending() || !late.isEmpty())
            conflict = conflictDetected();
        if (retry.pending()) {
            if (automatic && !conflict && !fault && !incomplete)
                retry.launch(eligible, policy.value("exclude").toArray());
            else
                retry.cancel();
        }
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
            if (receipt.contains("review")) {
                const auto command = reviewed.value(id);
                const auto target = decode(command.value("target").toObject());
                reasons[id] = target && receipt.value("review") == command.value("review")
                                  ? verify(*target, actual, obs)
                                  : QStringLiteral("previous history request");
                continue;
            }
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
                reasons[id] = verify(target, actual, obs);
                if (reasons[id] == "placement verified")
                    ++verified;
                continue;
            }
            if (claims.contains(selected) || (!manual.contains(id) && manual.values().contains(selected))) {
                reasons[id] = "reserved";
                continue;
            }
            // Unknown windows block only their own group. A fullscreen client in one app
            // must not prevent stable windows of a different app from being restored.
            if (unavailable.contains(actual.app) || unavailable.contains(QString())) {
                reasons[id] = "identity pending";
                continue;
            }
            if (!fault && (manual.contains(id) || early.contains(id) ||
                           (decideNow && (automatic || requested)) || (automatic && late.contains(id)))) {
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
        // One slow launch must retain the original deadline, even after the first receipts.
        if (deadline.isActive() && !eligible.windows.isEmpty() &&
            std::all_of(eligible.windows.keyBegin(), eligible.windows.keyEnd(),
                        [this](const QString &id) { return claims.contains(id); })) {
            deadline.stop();
            resetReadiness();
            requested = false;
        }
        if (decideNow)
            requested = false;
        decideNow = false;
        manual.clear();
        return moves;
    }
    History history;                     ///< Helper-thread SQLite owner.
    ReviewRequest review;                ///< At most one pending, confirmed history request.
    QMap<QString, QJsonObject> reviewed; ///< History targets for checking receipts separately from login.
    LoginRetry retry;                    ///< Independent, single-use failed-launch recovery.
    QJsonArray launchApps;          ///< Explicit per-app consent. Empty by default, independent of retry.
    bool retryEnabled = true;       ///< User preference, also requires automatic placement and both gates.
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
    QSet<QString> claims;           ///< Consumed saved destinations stay reserved after a window closes.
    QMap<QString, QString> manual;  ///< Explicit review choices pending a fresh sample.
    qint64 exitRevision = 0;        ///< New exit row eligible for cancellation in this generation only.
    QTimer deadline;                ///< Bounded startup observation.
    QTimer ready;                   ///< Request one fresh inventory for the earliest pending application.
    QElapsedTimer clock;            ///< Monotonic time base shared by every startup group.
    Readiness readiness;            ///< Independent, generation-local stability checks.
    QTimer settle;                  ///< One verification request after placement.
    int delay = 15000;              ///< Configurable observation interval in milliseconds.
    int excluded = 0;               ///< Filtered client count.
    int missing = 0;                ///< Saved windows in absent application groups.
    const bool armed = qEnvironmentVariableIntValue("KWORKSPACERECALL_ARMED") == 1; ///< Second explicit gate.
    bool conflict = false;        ///< Competing placement script or indeterminate script state.
    bool automatic = false;       ///< Login placement requires an armed helper and bridge.
    bool saveOnExit = true;       ///< Save once at the first session-end notification.
    bool frozen = false;          ///< Ignore teardown after the first save notification.
    bool started = false;         ///< Start the observation period only once per generation.
    bool decideNow = false;       ///< Consume one deadline on the next fresh inventory.
    bool requested = false;       ///< User asked for one bounded restore.
    bool configured = false;      ///< Privacy handshake completed.
    QJsonArray unavailable;       ///< Groups whose placeholders lack a normal frame.
    QJsonArray connectedOutputs;  ///< Current monitor IDs for early placement. Never copied into saved slots.
    bool incomplete = false;      ///< At least one client has no ordinary geometry.
    bool protectedSource = false; ///< Previous session still has unverified destinations.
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
