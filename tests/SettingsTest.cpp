/** @file SettingsTest.cpp
 * @brief Exercise the shipped KDE module with a temporary configuration and no login bus.
 */
#include <KCModule>
#include <KPluginFactory>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QListWidget>
#include <QPluginLoader>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTreeWidget>

/// Inspect a synthetic helper on the private lab bus. Change selection only. Return false on missing or unusable widgets.
static bool checkReview(QWidget *root)
{
    auto *tabs = root->findChild<QTabWidget *>();
    auto *list = root->findChild<QTreeWidget *>("Windows");
    auto *choices = root->findChild<QComboBox *>();
    auto *assign = root->findChild<QPushButton *>("Assign");
    if (!tabs || !list || !choices || !assign || list->topLevelItemCount() != 2)
        return false;
    tabs->setCurrentIndex(3);
    auto *history = root->findChild<QTreeWidget *>("Layouts");
    auto *restore = root->findChild<QPushButton *>("RestoreRevision");
    auto *apps = root->findChild<QListWidget *>("LaunchApps");
    if (!history || !history->currentItem() || !restore || !restore->isEnabled() || !apps ||
        apps->count() != 1 || apps->item(0)->checkState() != Qt::Unchecked)
        return false;
    apps->item(0)->setCheckState(Qt::Checked);
    tabs->setCurrentIndex(1);
    if (apps->item(0)->checkState() != Qt::Checked)
        return false;
    list->setCurrentItem(list->topLevelItem(0));
    return choices->count() == 10 && assign->isEnabled() && !assign->isHidden();
}

/// Load argv[1] on the GUI thread. Isolate all settings and bus calls. Return nonzero on any failed UI invariant.
int main(int argc, char **argv)
{
    QTemporaryDir home;
    if (!home.isValid() || argc != 2)
        return 1;
    qputenv("HOME", home.path().toUtf8());
    qputenv("XDG_CONFIG_HOME", home.path().toUtf8());
    qputenv("XDG_SESSION_TYPE", "wayland");
    qputenv("QT_QPA_PLATFORM", "offscreen");
    const auto lab = qEnvironmentVariable("WR_PRIVATE");
    if (lab.isEmpty())
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent-kworkspacerecall-lab");
    else if (!lab.startsWith("/tmp/kwr-lab-") || lab + "/runtime" != qEnvironmentVariable("XDG_RUNTIME_DIR"))
        return 1;
    QApplication app(argc, argv);
    QIcon::setThemeName("breeze");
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
    auto *root = panel->widget();
    if (!lab.isEmpty())
        return checkReview(root) ? 0 : 12;
    auto *save = root->findChild<QCheckBox *>("SaveOnExit");
    auto *restore = root->findChild<QCheckBox *>("Automatic");
    auto *retry = root->findChild<QCheckBox *>("RetryFailedLaunches");
    if (!retry || !retry->isChecked() || !retry->isEnabled())
        return 14;
    auto *delay = root->findChild<QDoubleSpinBox *>();
    auto *tabs = root->findChild<QTabWidget *>();
    auto *enable = root->findChild<QPushButton *>("Enable");
    if (!save || !save->isChecked() || !restore || !restore->isChecked() || !delay || delay->value() != 15 ||
        !tabs || tabs->count() != 5 || !enable || enable->isHidden())
        return 4;
    for (const auto &name : {"SaveNow", "RestoreNow", "RestoreRevision", "Assign", "Pause", "Forget"}) {
        auto *button = root->findChild<QPushButton *>(name);
        if (!button || button->isEnabled())
            return 5;
    }
    host.resize(640, 520);
    root->resize(host.size());
    host.show();
    root->show();
    const auto preview = qEnvironmentVariable("KWR_TEST_PREVIEW");
    for (int i = 0; i < tabs->count(); ++i) {
        tabs->setCurrentIndex(i);
        QApplication::processEvents();
        // Optional render of this isolated panel only. No existing session windows are queried.
        if (!preview.isEmpty() && !root->grab().save(preview + QString::number(i) + ".png"))
            return 6;
        if (auto *page = qobject_cast<QScrollArea *>(tabs->currentWidget())) {
            if (page->horizontalScrollBar()->maximum() > 0)
                return 7;
        }
    }
    // Small host windows can scroll vertically. The two automatic options must still fit horizontally.
    root->resize(460, 360);
    tabs->setCurrentIndex(0);
    QApplication::processEvents();
    if (qobject_cast<QScrollArea *>(tabs->currentWidget())->horizontalScrollBar()->maximum() > 0)
        return 13;
    QSettings prefs("KWorkspaceRecall", "Service");
    prefs.setValue("Automatic", false);
    prefs.setValue("RetryFailedLaunches", false);
    prefs.setValue("SaveOnExit", false);
    prefs.setValue("WaitMs", 1021);
    prefs.setValue("Exclude", QStringList{"org.example.hidden"});
    prefs.setValue("Hints", QStringList{"org.example.match"});
    prefs.setValue("LaunchApps", QStringList{"org.example.approved"});
    prefs.setValue("Suspended", true);
    prefs.sync();
    panel->load();
    auto *apps = root->findChild<QListWidget *>("LaunchApps");
    if (!apps || apps->isEnabled() || apps->count() != 1 || apps->item(0)->checkState() != Qt::Checked)
        return 17;
    if (retry->isChecked() || retry->isEnabled())
        return 15;
    if (save->isChecked() || restore->isChecked() || delay->isEnabled() || delay->value() != 1.021)
        return 8;
    save->click();
    panel->save();
    prefs.sync();
    if (!prefs.value("SaveOnExit").toBool() || prefs.value("Automatic").toBool() ||
        prefs.value("WaitMs").toInt() != 1021)
        return 9;
    panel->defaults();
    if (!apps->isEnabled() || apps->count() != 0)
        return 18;
    if (!retry->isChecked() || !retry->isEnabled())
        return 16;
    if (!save->isChecked() || !restore->isChecked() || !delay->isEnabled() || delay->value() != 15)
        return 10;
    panel->save();
    prefs.sync();
    return prefs.value("Automatic").toBool() && prefs.value("SaveOnExit").toBool() &&
                   prefs.value("WaitMs").toInt() == 15000 && prefs.value("Suspended").toBool() &&
                   prefs.value("Hints").toStringList().isEmpty() &&
                   prefs.value("LaunchApps").toStringList().isEmpty() &&
                   prefs.value("Exclude").toStringList() == QStringList{"org.example.hidden"}
               ? 0
               : 11;
}
