/** @file LoginRetry.cpp
 * @brief Limit recovery to current-session failures with an installed graphical desktop entry.
 */
#include "LoginRetry.h"
#include "ipc/Protocol.h"
#include <QRegularExpression>

namespace Restore
{
LoginRetry::LoginRetry()
{
    for (auto *timer : {&wait, &timeout, &placement, &stable}) {
        timer->setSingleShot(true);
        timer->setTimerType(Qt::PreciseTimer);
    }
    connect(&wait, &QTimer::timeout, this, &LoginRetry::scan);
    connect(&timeout, &QTimer::timeout, &probe, &QProcess::kill);
    connect(&probe, &QProcess::finished, this, &LoginRetry::collected);
    connect(&stable, &QTimer::timeout, this, &LoginRetry::refresh);
}

void LoginRetry::begin(bool enabled)
{
    cancel();
    observed.clear();
    launched.clear();
    // Login can overlap the previous application's shutdown by several seconds.
    if (enabled)
        wait.start(12000);
}

void LoginRetry::cancel()
{
    wait.stop();
    timeout.stop();
    stable.stop();
    placement.stop();
    candidates = {};
    lastPairs.clear();
    if (probe.state() != QProcess::NotRunning)
        probe.kill();
}

void LoginRetry::observe(const Layout &live, const QJsonArray &unavailable)
{
    if (!wait.isActive() && !timeout.isActive())
        return;
    for (const auto &window : live.windows)
        observed.insert(window.app);
    for (const auto &app : unavailable) {
        if (app.toString().isEmpty()) {
            cancel();
            return;
        }
        observed.insert(app.toString());
    }
}

void LoginRetry::scan()
{
    timeout.start(4000);
    probe.start("/usr/bin/python3", {"-I", "/usr/libexec/kworkspacerecall/login_failures.py"});
}

void LoginRetry::collected(int code, QProcess::ExitStatus status)
{
    const auto data = probe.readAllStandardOutput();
    if (!timeout.isActive() || code || status != QProcess::NormalExit || data.size() > 65536)
        return;
    candidates = unpack(data).value("candidates").toArray();
    if (pending())
        Q_EMIT refresh();
}

bool LoginRetry::pending() const
{
    return timeout.isActive() && !candidates.isEmpty() && candidates.size() <= 32;
}

void LoginRetry::launch(const Layout &eligible, const QJsonArray &exclusions)
{
    if (!pending())
        return;
    timeout.stop();
    QMap<QString, QSet<QString>> options;
    static const QRegularExpression safeId(QStringLiteral("\\A[A-Za-z0-9_][A-Za-z0-9_.+-]{0,239}\\z"));
    for (const auto &entry : candidates) {
        const auto record = entry.toObject();
        const auto id = record.value("id").toString();
        if (!safeId.match(id).hasMatch())
            continue;
        QSet<QString> names{normalize(id), normalize(record.value("class").toString())};
        names.remove(QString());
        bool blocked = false;
        for (const auto &name : names)
            blocked |= exclusions.contains(name) || observed.contains(name);
        if (blocked)
            continue;
        QSet<QString> matches;
        for (const auto &slot : eligible.windows)
            if (names.contains(slot.app))
                matches.insert(slot.app);
        if (matches.size() == 1)
            options[*matches.cbegin()].insert(id);
    }
    candidates = {};
    for (auto [app, ids] : options.asKeyValueRange()) {
        if (ids.size() != 1 || launched.contains(app))
            continue;
        if (QProcess::startDetached("/usr/bin/kstart", {"--application", *ids.cbegin()}))
            launched.insert(app);
    }
    if (!launched.isEmpty())
        placement.start(30000);
}

QSet<QString> LoginRetry::lateMatches(const QMap<QString, QString> &pairs, const Layout &live)
{
    if (!placement.isActive())
        return {};
    QMap<QString, QString> current;
    for (auto [handle, slot] : pairs.asKeyValueRange())
        if (launched.contains(live.windows.value(handle).app))
            current.insert(handle, slot);
    if (current != lastPairs) {
        lastPairs = current;
        stable.start(750);
        return {};
    }
    if (stable.isActive())
        return {};
    return QSet<QString>(current.keyBegin(), current.keyEnd());
}

int LoginRetry::count() const
{
    return launched.size();
}
} // namespace Restore
#include "LoginRetry.moc"
