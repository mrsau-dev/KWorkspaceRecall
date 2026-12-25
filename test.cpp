#include "core.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <random>
#include <numeric>
#include <iostream>
/// Run private SQLite and matching fixtures on main thread. Forward Qt arguments, abort on failure.
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    QTemporaryDir dir;
    require(dir.isValid());
    auto db=QSqlDatabase::addDatabase("QSQLITE");
    db.setDatabaseName(dir.filePath("test.db"));
    require(db.open());
    QSqlQuery q;
    require(q.exec("CREATE TABLE revisions(id INTEGER PRIMARY KEY)"));
    require(q.exec("CREATE TABLE slots(rev INTEGER,h INTEGER,app TEXT,k TEXT,d TEXT,x REAL,y REAL,w REAL,z REAL,PRIMARY KEY(rev,h))"));
    Inventory model;
    std::array<int,10> order;
    std::iota(order.begin(),order.end(),0);
    for(int i:order) model.observe(i,{"fixture",QString::number(i),QString::number(i%3+1),{0,0,700,536}});
    auto movie=model.live[0];
    movie.frame={0,0,5120,1440};
    model.observe(0,movie,true,false);
    model.observe(0,movie,true,true);
    auto other=model.live[1];
    other.frame.setWidth(900);
    model.observe(1,other);
    int source=checkpoint(model);
    model.frozen=true;
    model.observe(1,movie);
    require(model.live[1].frame.width()==900);
    model.frozen=false;
    model.observe(1,movie);
    checkpoint(model);
    model.live[9].frame={};
    try { checkpoint(model); return 1; } catch(const std::runtime_error &) {}
    require(q.exec("SELECT count(*) FROM revisions") && q.next() && q.value(0).toInt()==2);
    db.close();
    require(db.open());
    auto saved=readRevision(source);
    require(saved[0].frame.width()==700 && saved[1].frame.width()==900);
    std::mt19937 rng(42);
    for(int run=0;run<30;++run) {
        std::shuffle(order.begin(),order.end(),rng);
        Layout live;
        for(int i=0;i<10;++i) live[i]={"fixture",QString::number(order[i]),"1",{0,0,100,100}};
        auto pairs=match(saved,live);
        require(pairs.size()==10);
        for(int i=0;i<10;++i) require(pairs[i]==order[i] && saved[pairs[i]].desktop==QString::number(order[i]%3+1));
        live[0].controlled=true;
        require(match(saved,live).size()==9);
        live[1]=live[2];
        require(match(saved,live).size()==7);
        for(auto &s:live) s.key.clear();
        require(match(saved,live).empty());
    }
    std::cout<<"30 shuffled inventories, 300 exact matches. Ambiguity, intervention and revision checks passed.\n";
}
