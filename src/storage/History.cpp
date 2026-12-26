/** @file History.cpp
 * @brief Commit revisions atomically. Protect approved history from startup and teardown churn.
 */
#include "History.h"
#include <QDateTime>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <fcntl.h>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace Restore
{
/// Enforce a helper-thread SQL or integrity precondition. Throw a redacted failure on false.
static void check(bool ok)
{
    if (!ok)
        throw std::runtime_error("private checkpoint unavailable or invalid");
}

/// Release a named connection on its owning thread after all queries have gone out of scope.
static void closeConnection(QSqlDatabase &db)
{
    const auto name = db.connectionName();
    db.close();
    db = {};
    QSqlDatabase::removeDatabase(name);
}

History::History(const QString &path)
{
    // Create the file privately even if the caller's environment uses a permissive umask.
    const int fd = ::open(path.toLocal8Bit().constData(), O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
    check(fd >= 0);
    struct stat info{};
    bool safe = fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_uid == geteuid() &&
                info.st_nlink == 1 && !(info.st_mode & 0077);
    ::close(fd);
    check(safe);
    db = QSqlDatabase::addDatabase("QSQLITE", QUuid::createUuid().toString());
    try {
        db.setDatabaseName(path);
        db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=350");
        check(db.open());
        QSqlQuery q(db);
        check(q.exec("PRAGMA user_version") && q.next());
        const int version = q.value(0).toInt();
        check(version == 0 || version == 1);
        q.finish();
        check(q.exec("PRAGMA synchronous=FULL"));
        check(q.exec("PRAGMA secure_delete=ON"));
        if (version == 0) {
            check(q.exec("SELECT count(*) FROM sqlite_master WHERE type='table'") && q.next() &&
                  !q.value(0).toInt());
            q.finish();
            check(db.transaction());
            check(q.exec("CREATE TABLE revisions(id INTEGER PRIMARY KEY AUTOINCREMENT,created TEXT NOT NULL,"
                         "generation TEXT NOT NULL,reason TEXT NOT NULL,promoted INTEGER NOT NULL,body BLOB "
                         "NOT NULL)"));
            check(q.exec("PRAGMA user_version=1"));
            check(db.commit());
        }
    } catch (...) {
        closeConnection(db);
        throw;
    }
}

History::~History()
{
    closeConnection(db);
}

Revision History::source() const
{
    return recent(1).value(0);
}

QList<Revision> History::recent(int limit) const
{
    QSqlQuery q(db);
    check(
        q.exec("SELECT id,body,created,generation,reason FROM revisions WHERE promoted=1 ORDER BY id DESC"));
    bool invalid = false;
    QList<Revision> rows;
    while (rows.size() < qBound(1, limit, 20) && q.next()) {
        if (auto data = parse(q.value(1).toByteArray())) {
            // Remove shell overlays from older login sources without rewriting the user's history.
            const bool explicitlyEmpty = data->windows.isEmpty();
            removeLogoutSurfaces(*data);
            if (data->windows.isEmpty() && !explicitlyEmpty)
                continue;
            rows.append({q.value(0).toLongLong(), *data, q.value(2).toString(), q.value(3).toString(),
                         q.value(4).toString()});
            continue;
        }
        invalid = true;
    }
    check((!invalid || !rows.empty()) && !q.lastError().isValid());
    return rows;
}

qint64 History::save(const Layout &layout, const QString &generation, const QString &reason, bool promote)
{
    const auto bytes = serialize(layout);
    check(parse(bytes).has_value() && (!layout.windows.empty() || reason == "manual"));
    check(db.transaction());
    try {
        QSqlQuery q(db);
        check(q.prepare("SELECT id,body FROM revisions WHERE promoted=? ORDER BY id DESC LIMIT 1"));
        q.addBindValue(int(promote));
        check(q.exec());
        if (q.next() && q.value(1).toByteArray() == bytes) {
            auto id = q.value(0).toLongLong();
            q.finish();
            check(db.commit());
            return id;
        }
        q.finish();
        check(q.prepare("INSERT INTO revisions(created,generation,reason,promoted,body) VALUES(?,?,?,?,?)"));
        q.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
        q.addBindValue(generation);
        q.addBindValue(reason);
        q.addBindValue(int(promote));
        q.addBindValue(bytes);
        check(q.exec());
        auto id = q.lastInsertId().toLongLong();
        // Prune each class separately so speculative inventories cannot evict a good login source.
        // Keep the previous twenty intact until a cancellable exit has become a past session.
        check(q.prepare("DELETE FROM revisions WHERE id NOT IN "
                        "(SELECT id FROM revisions WHERE promoted=1 ORDER BY id DESC LIMIT ?) AND id NOT IN "
                        "(SELECT id FROM revisions WHERE promoted=0 ORDER BY id DESC LIMIT 5)"));
        q.addBindValue(reason == "exit" ? 21 : 20);
        check(q.exec());
        check(db.commit());
        return id;
    } catch (...) {
        db.rollback();
        throw;
    }
}

void History::cancelExit(qint64 id, const QString &generation)
{
    QSqlQuery q(db);
    check(q.prepare("DELETE FROM revisions WHERE id=? AND generation=? AND reason='exit' AND promoted=1 "
                    "AND id=(SELECT MAX(id) FROM revisions WHERE promoted=1)"));
    q.addBindValue(id);
    q.addBindValue(generation);
    check(q.exec() && q.numRowsAffected() == 1);
}

void History::clear()
{
    QSqlQuery q(db);
    check(q.exec("DELETE FROM revisions"));
    check(q.exec("VACUUM"));
}
} // namespace Restore
