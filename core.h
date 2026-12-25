#pragma once
#include <QSqlError>
#include <QSqlDatabase>
#include <QMap>
#include <QRectF>
#include <QSqlQuery>
#include <QVariant>
#include <stdexcept>
#include <cmath>

/// Single helper thread only. Keys are ephemeral handles within one generation.
struct Slot {
    QString app; ///< Approved application.
    QString key; ///< Validated persistent identity.
    QString desktop; ///< Desktop ID.
    QRectF frame; ///< Last ordinary logical frame.
    bool controlled=false; ///< Manual intervention in this generation.
};
using Layout=QMap<int,Slot>;

/// Check bounded synthetic slot fields on helper thread. Return false on invalid geometry or missing identity.
inline bool valid(const Slot &s) {
    auto r=s.frame;
    return !s.app.isEmpty() && !s.desktop.isEmpty() && r.isValid()
        && std::abs(r.x())<100000 && std::abs(r.y())<100000
        && r.width()<100000 && r.height()<100000;
}

/// Helper-thread inventory for one generation. Caller supplies ordered events.
struct Inventory {
    Layout live; ///< Consolidated by handle until checkpoint.
    bool frozen=false; ///< Reject teardown changes until cancel and full resync.
    /// Accept valid ordinary samples only. Preserve manual cancellation even during transitions.
    void observe(int id, Slot s, bool requested=false, bool actual=false) {
        if(frozen) return;
        if(live.contains(id)) live[id].controlled |= s.controlled;
        if(requested || actual || !valid(s)) return;
        s.controlled |= live.value(id).controlled;
        live[id]=s;
    }
};

/// Helper-thread dry run after observation deadline. Return unique exact matches only.
/// A missing or duplicate key yields no assignment. Include controlled windows in counts.
inline QMap<int,int> match(const Layout &saved,const Layout &live) {
    /// Collect compatible handles synchronously without modifying inventory.
    auto candidates=[](const Layout &all,const Slot &s){
        QList<int> ids;
        for(auto i=all.begin();i!=all.end();++i)
            if(i->app==s.app && i->key==s.key) ids.append(i.key());
        return ids;
    };
    QMap<int,int> result;
    for(auto i=live.begin();i!=live.end();++i) {
        auto ids=candidates(saved,*i);
        if(valid(*i) && !i->controlled && !i->key.isEmpty() && ids.size()==1
           && valid(saved.value(ids.first())) && candidates(live,*i).size()==1)
            result.insert(i.key(),ids.first());
    }
    return result;
}

/// Require successful SQL or invariant on helper thread. Throw without leaking private data.
inline void require(bool ok) {
    if(!ok) throw std::runtime_error("checkpoint or invariant failed");
}

/// Append immutable revision to initialized default helper connection. Roll back on any failure.
/// Caller controls rotation and selects the protected source explicitly.
inline int checkpoint(const Inventory &model,bool explicitEmpty=false) {
    require(!model.frozen && (explicitEmpty || !model.live.empty()));
    auto db=QSqlDatabase::database();
    require(db.transaction());
    try {
        QSqlQuery q;
        require(q.exec("INSERT INTO revisions DEFAULT VALUES"));
        int rev=q.lastInsertId().toInt();
        require(q.prepare("INSERT INTO slots VALUES(?,?,?,?,?,?,?,?,?)"));
        for(auto i=model.live.begin();i!=model.live.end();++i) {
            require(valid(*i));
            auto r=i->frame;
            QVariantList values{rev,i.key(),i->app,i->key,i->desktop,r.x(),r.y(),r.width(),r.height()};
            for(int j=0;j<values.size();++j) q.bindValue(j,values[j]);
            require(q.exec());
        }
        require(db.commit());
        return rev;
    } catch(...) { db.rollback(); throw; }
}

/// Read an explicit revision on helper thread. Throw on missing revision, invalid row or SQL failure.
inline Layout readRevision(int rev) {
    QSqlQuery q;
    require(q.exec("SELECT id FROM revisions WHERE id="+QString::number(rev)) && q.next());
    require(q.exec("SELECT * FROM slots WHERE rev="+QString::number(rev)));
    Layout result;
    while(q.next()) {
        Slot s{q.value(2).toString(),q.value(3).toString(),q.value(4).toString(),
               {q.value(5).toDouble(),q.value(6).toDouble(),q.value(7).toDouble(),q.value(8).toDouble()}};
        require(valid(s));
        result.insert(q.value(1).toInt(),s);
    }
    require(!q.lastError().isValid());
    return result;
}
