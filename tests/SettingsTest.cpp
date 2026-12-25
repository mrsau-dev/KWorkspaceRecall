/** @file SettingsTest.cpp
 * @brief Load the built KDE module with a temporary configuration and no login bus.
 */
#include <KCModule>
#include <KPluginFactory>
#include <QApplication>
#include <QCheckBox>
#include <QPluginLoader>
#include <QSpinBox>
#include <QTemporaryDir>

/// Load the plugin path from argv on the GUI thread. Nonzero means load, isolation, or default-policy failure.
int main(int argc, char **argv)
{
    QTemporaryDir home;
    if (!home.isValid() || argc != 2)
        return 1;
    qputenv("HOME", home.path().toUtf8());
    qputenv("XDG_CONFIG_HOME", home.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent-workspace-restore-lab");
    QApplication app(argc, argv);
    QPluginLoader loader(argv[1]);
    auto *factory = qobject_cast<KPluginFactory *>(loader.instance());
    if (!factory) {
        qWarning() << loader.errorString();
        return 2;
    }
    QWidget host;
    std::unique_ptr<KCModule> panel(factory->create<KCModule>(&host));
    if (!panel)
        return 3;
    panel->defaults();
    auto *check = panel->widget()->findChild<QCheckBox *>();
    auto *delay = panel->widget()->findChild<QSpinBox *>();
    return check && !check->isEnabled() && !check->isChecked() && delay && delay->value() == 15000 ? 0 : 4;
}
