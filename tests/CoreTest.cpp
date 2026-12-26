/** @file CoreTest.cpp
 * @brief Offline Qt Test regressions. Each slot runs synchronously on the test application's thread.
 * Failed assertions report the input and line to CTest. No user data or display is required.
 */
#include "service/Readiness.h"
#include "storage/History.h"
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest/QTest>
#include <numeric>
#include <random>
using namespace Restore;

/// Build an independent synthetic desktop inventory in memory. No external dependencies.
static Layout example()
{
    Layout l;
    l.names = {{"d1", "One"}, {"d2", "Two"}, {"d3", "Three"}};
    for (int i = 0; i < 10; ++i) {
        Slot s;
        s.app = "synthetic";
        s.hint = QString::number(i);
        s.desktops = {QString("d%1").arg(i % 3 + 1)};
        s.area = {0, 0, 5120, 1440};
        s.frame = {double(100 + i * 20), 20, 700, 536};
        s.output = "panel";
        l.windows.insert(QString::number(i), s);
    }
    return l;
}

/// Verify each policy against explicit expected results, independent of a running compositor.
class CoreTest final : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    /// Verify changed documents, clashing project evidence, missing peers and legacy records offline.
    void identityEvidence()
    {
        auto saved = example();
        const QString shared(64, 'a'), first(64, 'b'), second(64, 'c');
        saved.windows["0"].parts = {shared, first};
        saved.windows["1"].parts = {shared, second};
        auto live = saved;
        live.windows["0"].hint = "changed";
        live.windows["1"].hint = "edited";
        std::swap(live.windows["0"], live.windows["1"]);
        QCOMPARE(match(saved, live).pairs.value("1"), "0");
        QCOMPARE(match(saved, live).pairs.value("0"), "1");
        QCOMPARE(parse(serialize(saved))->windows["0"].parts.size(), 2);
        live.windows["0"].parts.append(first);
        QVERIFY(!match(saved, live).pairs.contains("1"));
        live.windows.remove("0");
        QVERIFY(!match(saved, live).pairs.contains("1"));
        saved.windows["0"].parts = {"raw"};
        QVERIFY(!parse(serialize(saved)));
        saved = example();
        for (auto &slot : saved.windows)
            slot.hint.clear();
        saved.windows["0"].instance = first;
        saved.windows["1"].instance = second;
        live = saved;
        std::swap(live.windows["0"], live.windows["1"]);
        QCOMPARE(match(saved, live).pairs.value("0"), "1");
        live.windows["0"].instance = first;
        QVERIFY(match(saved, live).pairs.isEmpty());
    }
    /// Simulate both transition edges and a simultaneous resize. Fail if either normal frame is lost.
    void fullscreen()
    {
        WindowGeometryTracker movie, editor;
        const QRectF original(2210, 452, 700, 536), wide(0, 0, 5120, 1440);
        QVERIFY(!movie.normalFrame());
        QCOMPARE(movie.capture(original, false, false), CaptureResult::Accepted);
        QCOMPARE(movie.capture(wide, true, false), CaptureResult::FullscreenPending);
        QCOMPARE(movie.capture(wide, true, true), CaptureResult::FullscreenActive);
        QCOMPARE(editor.capture({-1250, 10, 900, 686}, false, false), CaptureResult::Accepted);
        QCOMPARE(movie.capture(wide, false, true), CaptureResult::FullscreenPending);
        QCOMPARE(movie.capture({}, false, false), CaptureResult::InvalidGeometry);
        QCOMPARE(movie.capture(original, false, false), CaptureResult::Unchanged);
        QCOMPARE(*movie.normalFrame(), original);
        QCOMPARE(editor.normalFrame()->width(), 900.);
    }
    /// Randomize ten independent labels and check all 300 assignments against precomputed desktop numbers.
    void shuffled()
    {
        auto saved = example();
        std::array<int, 10> order;
        std::iota(order.begin(), order.end(), 0);
        std::mt19937 rng(42);
        for (int run = 0; run < 30; ++run) {
            std::shuffle(order.begin(), order.end(), rng);
            Layout live;
            for (int i = 0; i < 10; ++i) {
                auto &s = live.windows[QString::number(i)];
                s.app = "synthetic";
                s.hint = QString::number(order[i]);
                s.desktops = {"d1"};
            }
            auto result = match(saved, live);
            QCOMPARE(result.pairs.size(), 10);
            for (int i = 0; i < 10; ++i) {
                auto id = result.pairs.value(QString::number(i));
                QCOMPARE(id, QString::number(order[i]));
                QCOMPARE(saved.windows[id].desktops.first(), QString("d%1").arg(order[i] % 3 + 1));
            }
        }
    }
    /// Ensure duplicate hints, indistinguishable peers and manual intervention cannot force a speculative move.
    void ambiguity()
    {
        auto saved = example();
        auto live = saved;
        live.windows["0"].hint = "1";
        QCOMPARE(match(saved, live, {"0"}).pairs.size(), 8);
        for (auto &s : saved.windows)
            s.hint.clear();
        QVERIFY(match(saved, saved).pairs.empty());
        saved.windows["0"].key = "trusted";
        QCOMPARE(match(saved, saved).pairs.size(), 1);
        saved.windows["1"].key = "trusted";
        QVERIFY(match(saved, saved).pairs.empty());
        auto singleton = saved;
        singleton.windows = {{"x", saved.windows["2"]}};
        QCOMPARE(match(singleton, singleton).pairs.size(), 1);
        QVERIFY(match(singleton, singleton, {"x"}).pairs.empty());
        QCOMPARE(match(saved, {}).missing.size(), 10);
    }
    /// Drive two apps on a synthetic clock. Fail if an arrival delays a peer or consumes its deadline.
    void independentWindows()
    {
        auto saved = example();
        saved.windows["0"].app = "one";
        saved.windows["1"].app = "two";
        Layout live;
        live.windows["a"] = saved.windows["0"];
        Readiness pending;
        auto pairs = match(saved, live).pairs;
        QCOMPARE(pending.update(saved, live, pairs, 0).nextMs, 150);
        live.windows["b"] = saved.windows["1"];
        pairs = match(saved, live).pairs;
        QCOMPARE(pending.update(saved, live, pairs, 90).nextMs, 60);
        QVERIFY(pending.update(saved, live, pairs, 149).handles.isEmpty());
        const auto first = pending.update(saved, live, pairs, 150);
        QCOMPARE(first.handles, QSet<QString>{"a"});
        QCOMPARE(first.nextMs, 90);
        pairs.remove("a"); // Receipt from the first client. Eight unrelated windows are still absent.
        const auto second = pending.update(saved, live, pairs, 240);
        QCOMPARE(second.handles, QSet<QString>{"b"});
        QCOMPARE(second.nextMs, 0);
    }
    /// Model a disappearing output, a competing window and a manual veto. No stale time may survive.
    void unstableWindows()
    {
        auto saved = example();
        auto slot = saved.windows["0"];
        slot.hint.clear();
        saved.windows = {{"0", slot}};
        Layout live = saved;
        Readiness pending;
        const auto pairs = match(saved, live).pairs;
        QCOMPARE(pending.update(saved, live, pairs, 0).nextMs, 150);
        QCOMPARE(pending.update(saved, live, {}, 130).nextMs, 0);
        QCOMPARE(pending.update(saved, live, pairs, 500).nextMs, 150);
        live.windows["duplicate"] = slot;
        QVERIFY(pending.update(saved, live, match(saved, live).pairs, 650).handles.isEmpty());
        live = saved;
        QCOMPARE(pending.update(saved, live, pairs, 660).nextMs, 150);
        QVERIFY(pending.update(saved, live, match(saved, live, {"0"}).pairs, 815).handles.isEmpty());
        QCOMPARE(pending.update(saved, live, pairs, 900).nextMs, 150);
    }
    /// Swap two unique hints before expiry and check that a complete multi-window group starts over.
    void changedAssignments()
    {
        auto saved = example();
        auto live = saved;
        Readiness pending;
        QCOMPARE(pending.update(saved, live, match(saved, live).pairs, 0).nextMs, 750);
        std::swap(live.windows["0"].hint, live.windows["1"].hint);
        const auto changed = match(saved, live).pairs;
        QCOMPARE(pending.update(saved, live, changed, 700).nextMs, 750);
        QVERIFY(pending.update(saved, live, changed, 750).handles.isEmpty());
        QCOMPARE(pending.update(saved, live, changed, 1450).handles.size(), 10);
        live.windows.remove("0");
        const auto partial = pending.update(saved, live, match(saved, live).pairs, 1550);
        QVERIFY(partial.handles.isEmpty());
        QCOMPARE(partial.nextMs, 0);
    }
    /// Verify stable IDs, unambiguous names, pinned membership and refusal of ordinal guesses.
    void desktops()
    {
        auto saved = example(), live = saved;
        auto s = saved.windows["0"];
        live.names["d1"] = "Renamed";
        QVERIFY(resolveDesktops(s, saved, live));
        live.names.remove("d1");
        QVERIFY(!resolveDesktops(s, saved, live));
        live.names["other"] = "One";
        live.names["also"] = "One";
        QVERIFY(!resolveDesktops(s, saved, live));
        live.names.remove("also");
        QVERIFY(resolveDesktops(s, saved, live));
        QCOMPARE(s.desktops.first(), QString("other"));
        s.desktops.clear();
        QVERIFY(resolveDesktops(s, saved, live) && s.desktops.empty());
    }
    /// Map negative origins and fractional work areas. Impossible constraints must fail closed.
    void geometry()
    {
        QRectF from(-2000, 0, 2000, 1000), to(0, 25, 1000, 500);
        QCOMPARE(project({-1500, 20, 800, 400}, from, to), QRectF(250, 35, 400, 200));
        QCOMPARE(project({-2200, 0, 3000, 2000}, from, to), to);
        QVERIFY(!project(from, from, to, {1001, 10}).isValid());
        QVERIFY(!usable({0, 0, INFINITY, 10}));
        QCOMPARE(normalize("/apps/Org.Example.desktop"), QString("org.example"));
        QVERIFY(near(to, to.adjusted(2, 2, -2, -2)));
        QVERIFY(!near(to, to.adjusted(0, 0, 3, 0)));
    }
    /// Corrupt one slot and verify complete rejection including explicit pinned-state representation.
    void validation()
    {
        auto l = example();
        l.windows["0"].desktops.clear();
        QVERIFY(parse(serialize(l)));
        l.windows["1"].frame = {};
        QVERIFY(!parse(serialize(l)));
        QVERIFY(!parse("{}"));
        auto slot = encode(l.windows["0"]);
        slot.remove("desktops");
        QVERIFY(!decode(slot));
    }
    /// Simulate an old login checkpoint with three shell overlays. Keep all ten real slots, including pinned ones.
    void logoutSurfaces()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        History history(dir.filePath("shell.db"));
        auto l = example();
        l.windows["0"].desktops.clear();
        for (int i = 0; i < 3; ++i) {
            auto overlay = l.windows["0"];
            overlay.app = "ksmserver-logout-greeter";
            l.windows.insert(QString("greeter-%1").arg(i), overlay);
        }
        history.save(l, "old", "settled", true);
        removeLogoutSurfaces(l);
        QCOMPARE(l.windows.size(), 10);
        QCOMPARE(serialize(history.source().layout), serialize(l));
        QCOMPARE(match(history.source().layout, l).missingCount, 0);
    }
    /// Use a private store to verify generation, type and recency checks. Fail if cancellation loses a save.
    void cancelledExit()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        History history(dir.filePath("exit.db"));
        auto l = example();
        const auto manual = history.save(l, "a", "manual", true);
        QCOMPARE(history.save(l, "a", "exit", true), manual);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, history.cancelExit(manual, "a"));
        l.windows["0"].frame.moveLeft(400);
        const auto first = history.save(l, "a", "exit", true);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, history.cancelExit(first, "b"));
        l.windows["0"].frame.moveLeft(600);
        const auto next = history.save(l, "b", "exit", true);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, history.cancelExit(first, "a"));
        QCOMPARE(history.source().id, next);
        QCOMPARE(history.source().generation, QString("b"));
        history.cancelExit(next, "b");
        QCOMPARE(history.source().id, first);
        history.cancelExit(first, "a");
        QCOMPARE(history.source().id, manual);
    }
    /// Reopen a private database and verify independent retention, deduplication, manual empty and clearing.
    void recovery()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto file = dir.filePath("layout.db");
        auto l = example();
        {
            History history(file);
            QCOMPARE(history.save(l, "a", "settled", true), 1);
            QCOMPARE(history.save(l, "a", "periodic", true), 1);
            for (int i = 0; i < 32; ++i) {
                l.windows["0"].frame.moveLeft(i);
                history.save(l, "b", "startup", false);
            }
            QCOMPARE(history.source().id, 1);
        }
        History history(file);
        QCOMPARE(history.source().layout.windows["0"].frame.left(), 100.);
        l.windows.clear();
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, history.save(l, "b", "settled", true));
        history.save(l, "b", "manual", true);
        QVERIFY(history.source().layout.windows.empty());
        history.clear();
        QCOMPARE(history.source().id, 0);
    }
    /// Read promoted revisions newest first and verify the twenty-save limit without changing the source.
    void recentHistory()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        History h(dir.filePath("recent.db"));
        auto layout = example();
        for (int i = 1; i <= 24; ++i) {
            layout.windows["0"].frame.moveLeft(i);
            h.save(layout, "test", "manual", true);
        }
        h.save(layout, "test", "pending", false);
        const auto recent = h.recent();
        QCOMPARE(recent.size(), 20);
        QCOMPARE(recent.first().id, 24);
        QCOMPARE(recent.last().id, 5);
        QCOMPARE(recent.last().reason, "manual");
        QCOMPARE(h.source().id, 24);
    }
    /// Inject an SQL abort and corrupt the newest row. Expect rollback and recovery from the previous revision.
    void rollback()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto file = dir.filePath("test.db");
        auto l = example();
        {
            History h(file);
            h.save(l, "a", "settled", true);
            l.windows.remove("0");
            h.save(l, "a", "settled", true);
            auto db = QSqlDatabase::addDatabase("QSQLITE", "fault");
            db.setDatabaseName(file);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec(
                "CREATE TRIGGER fail BEFORE INSERT ON revisions BEGIN SELECT RAISE(ABORT,'fixture'); END"));
            l.windows.remove("1");
            QVERIFY_THROWS_EXCEPTION(std::runtime_error, h.save(l, "b", "settled", true));
            QCOMPARE(h.source().id, 2);
            QVERIFY(q.exec("UPDATE revisions SET body='broken' WHERE id=2"));
            QCOMPARE(h.source().id, 1);
            QVERIFY(q.exec("PRAGMA user_version=99"));
        }
        QSqlDatabase::removeDatabase("fault");
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, History{file});
    }
};
QTEST_GUILESS_MAIN(CoreTest)
#include "CoreTest.moc"
