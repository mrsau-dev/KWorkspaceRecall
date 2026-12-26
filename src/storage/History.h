/** @file History.h
 * @brief One private SQLite connection per helper. Never construct inside the compositor.
 */
#pragma once
#include "core/Layout.h"
#include <QSqlDatabase>

namespace Restore
{
/// Recovery point selected and validated at startup.
struct Revision {
    qint64 id = 0;      ///< Zero indicates no previous session.
    Layout layout;      ///< Validated saved windows and desktop names.
    QString timestamp;  ///< UTC timestamp of this checkpoint.
    QString generation; ///< Originating bridge. A helper restart alone is not a new login.
    QString reason;     ///< Internal save event, such as manual or exit.
};

/**
 * @brief Transactional, bounded history with separate restore and recovery records.
 * @note All calls, including destruction, belong to the creating helper thread.
 * SQL failures throw std::runtime_error without leaking private layout data.
 */
class History final
{
  public:
    /// Open a private database path and initialize schema 1, rejecting foreign versions and unsafe files.
    explicit History(const QString &path);
    /// Close and unregister the owned connection on the helper thread. Does not flush unsaved state.
    ~History();
    /// Connections cannot be shared or copied between instances.
    History(const History &) = delete;
    /// Assignment would alias a Qt SQL connection and is intentionally forbidden.
    History &operator=(const History &) = delete;
    /// Read the newest promoted valid record. Throw if promoted history exists but none is readable.
    Revision source() const;
    /// Return up to twenty valid promoted saves, newest first, without modifying the source.
    /// A smaller positive limit shortens the query. SQL failures or wholly damaged records throw.
    QList<Revision> recent(int limit = 20) const;
    /**
     * @brief Store a complete layout or keep it as an unpromoted recovery candidate.
     * @param layout Validated current inventory.
     * @param generation Ephemeral compositor instance ID for diagnostics.
     * @param reason Short internal event name. Only "manual" can save an empty workspace.
     * @param promote Whether this record may become the next login's source.
     * @return Existing or new revision ID. Invalid data or SQL errors throw and roll back.
     */
    qint64 save(const Layout &layout, const QString &generation, const QString &reason, bool promote);
    /**
     * @brief Undo a cancelled logout on the owning thread.
     * @param id Newly inserted exit revision. Never pass a reused source ID.
     * @param generation Compositor that announced and then cancelled this exit.
     * @details Delete only the matching latest exit record. Throw on a mismatch or SQL failure.
     */
    void cancelExit(qint64 id, const QString &generation);
    /// Delete all records and compact the private database. Throw on SQL failure.
    void clear();

  private:
    QSqlDatabase db; ///< Named connection owned solely by this object.
};
} // namespace Restore
