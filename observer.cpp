#include <plugin.h>
#include <workspace.h>
#include <window.h>
#include <virtualdesktops.h>
using namespace KWin;
/// Isolated compositor instrumentation only.
class Observer final : public Plugin {
public:
    /// Attach synchronously on compositor thread. Existing clients may lack earlier transitions.
    Observer() {
        qInfo()<<"PROBE desktops"<<VirtualDesktopManager::self()->count();
        connect(workspace(), &Workspace::windowAdded,this,&Observer::watch);
        for(auto *w: workspace()->windows()) watch(w);
    }
private:
    /// Register a normal client on compositor thread. Ignore other roles.
    void watch(Window *w) {
        if(!w->isNormalWindow()) return;
        /// Sample live state inline until sender or observer dies. No recovery for dropped diagnostics.
        auto sample=[w]{
            qInfo()<<"PROBE"<<w->internalId()<<w->frameGeometry()
                   <<"requested"<<w->isRequestedFullScreen()<<"actual"<<w->isFullScreen();
        };
        connect(w,&Window::frameGeometryChanged,this,sample);
        connect(w,&Window::fullScreenChanged,this,sample);
        connect(w,&Window::desktopsChanged,this,sample);
        sample();
    }
};
/// Loader for the exact KWin plugin ABI.
class Factory final : public PluginFactory {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PluginFactory_iid FILE "probe.json")
    Q_INTERFACES(KWin::PluginFactory)
public:
    /// Return owned observer during compositor initialization. Allocation failure is fatal.
    std::unique_ptr<Plugin> create() const override { return std::make_unique<Observer>(); }
};
#include "observer.moc"
