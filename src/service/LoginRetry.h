/** @file LoginRetry.h
 * @brief One bounded, evidence-based retry per missing application on the helper's event loop.
 */
#pragma once
#include "core/Layout.h"
#include <QProcess>
#include <QTimer>

namespace Restore
{
/// Helper-thread state only. A missing probe, an unknown launcher or a cancelled session causes no launch.
class LoginRetry final : public QObject
{
    Q_OBJECT
  public:
    /// Create idle timers and a read-only child probe. No processes or files are opened until begin().
    LoginRetry();
    /// Reset this generation. Arm one scan for failed launches and/or explicitly approved saved apps.
    /// Empty permissions leave the timer idle. Does not start an application or query the system.
    void begin(bool retryFailures, const QJsonArray &approved);
    /// Cancel outstanding work and discard old evidence. Do not stop any application already launched.
    void cancel();
    /// Remember every app seen in this session. Unknown placeholders prevent unsafe duplicate launches.
    void observe(const Layout &live, const QJsonArray &unavailable);
    /// Return whether fresh launch evidence needs the competing-script check. No I/O or failure result.
    bool pending() const;
    /**
     * @brief Consume one set of results after a fresh KWin inventory and a successful safety check.
     * @param eligible Saved layout after exclusion filtering.
     * @param exclusions Normalized application IDs the user never wants restored.
     * @details Invoke KDE only for one unambiguous installed launcher per absent app. Failed requests
     * are never retried again. No shell command, document, argument or URL is taken from a snapshot.
     */
    void launch(const Layout &eligible, const QJsonArray &exclusions);
    /**
     * @brief Return the live handles of stable late matches for apps launched by this retry.
     * @param pairs Fresh one-to-one matches after manual-control and identity checks.
     * @param live Same inventory used to obtain the matches.
     * @details Request another observation for new pairs. Timed out or changing pairs receive no moves.
     */
    QSet<QString> lateMatches(const QMap<QString, QString> &pairs, const Layout &live);
    /// Return the number of KDE launch requests accepted this generation. No I/O.
    int count() const;
  Q_SIGNALS:
    /// Ask the coordinator for a fresh inventory. Does not authorize an application launch or placement.
    void refresh();

  private:
    /// Run the installed read-only probe once. A missing executable yields no candidates.
    void scan();
    /// Consume a successful child result only while the time limit is active. Malformed JSON is ignored.
    void collected(int code, QProcess::ExitStatus status);
    QTimer wait;               ///< Allow the old instance to finish exiting before retrying.
    QTimer timeout;            ///< Bound both systemd inspection and the wait for a fresh KWin inventory.
    QTimer placement;          ///< Newly launched applications have their own bounded placement window.
    QTimer stable;             ///< Coalesce a fresh group of late matches before moving any of them.
    QProcess probe;            ///< Isolated, read-only systemd query, never a child application.
    bool retryEnabled = false; ///< Independent permission to recover confirmed Plasma startup failures.
    QJsonArray permitted;      ///< Saved applications explicitly authorized for a missing launch.
    QJsonArray candidates;     ///< Validated launcher metadata, consumed once.
    QSet<QString> observed;    ///< Includes applications that opened and were then closed manually.
    QSet<QString> launched;    ///< Only these applications can be placed beyond the normal deadline.
    QMap<QString, QString> lastPairs; ///< Previous late window identities for the stability check.
};
} // namespace Restore
