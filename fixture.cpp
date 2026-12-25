#include <QGuiApplication>
#include <QWindow>
#include <QBackingStore>
#include <QTimer>
/// Synthetic raster client with solid fill.
struct Client : QWindow {
    QBackingStore store{this}; ///< GUI-thread buffer.
    /// Paint on exposure or skip hidden surfaces. Platform failures propagate to Qt.
    void exposeEvent(QExposeEvent *) override {
        if(!isExposed()) return;
        store.resize(size());
        QRect r({},size());
        store.beginPaint(r);
        store.endPaint();
        store.flush(r);
    }
};
/// Exercise two surfaces on GUI thread. Forward platform arguments and return Qt status.
int main(int argc,char **argv) {
    QGuiApplication app(argc,argv);
    Client a,b;
    a.resize(700,500); b.resize(800,600);
    a.show(); b.show();
    QTimer::singleShot(600,&a,&QWindow::showFullScreen);
    /// Resize the second live surface during playback on the GUI thread.
    QTimer::singleShot(1100,&b,[&]{b.resize(900,650);});
    QTimer::singleShot(1700,&a,&QWindow::showNormal);
    QTimer::singleShot(2400,&app,&QCoreApplication::quit);
    return app.exec();
}
