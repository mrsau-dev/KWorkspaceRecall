/** @file Settings.cpp
 * @brief Native KDE settings, local diagnostics and explicit ambiguity review.
 * All widgets and callbacks live on the settings GUI thread. No access to KWin objects.
 */
#include "ipc/Protocol.h"
#include <KCModule>
#include <KPluginFactory>
#include <QCheckBox>
#include <QComboBox>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QFormLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

/// KCM entry point. Settings persist locally even if the user service is offline.
class Settings final : public KCModule
{
    Q_OBJECT
  public:
    /// Construct the GUI for the supplied host and metadata. A missing service disables live actions.
    Settings(QObject *parent, const KPluginMetaData &data) : KCModule(parent, data)
    {
        auto *container = new QVBoxLayout(widget());
        auto *tabs = new QTabWidget(widget());
        container->addWidget(tabs);
        auto *page = new QWidget(tabs);
        tabs->addTab(page, tr("&Restore"));
        auto *form = new QFormLayout(page);
        automatic = new QCheckBox(tr("&Automatically place reopened windows"), page);
        form->addRow(automatic);
        delay = new QSpinBox(page);
        delay->setRange(500, 60000);
        delay->setSuffix(tr(" ms"));
        delay->setToolTip(tr("Place windows sooner when every saved window has a stable, unique match."));
        form->addRow(tr("&Maximum startup wait"), delay);
        excluded = new QLineEdit(page);
        hints = new QLineEdit(page);
        form->addRow(tr("&Excluded application IDs"), excluded);
        form->addRow(tr("&Title matching for"), hints);
        auto *privacy =
            new QLabel(tr("Separate application IDs with commas. Title matching saves a salted fingerprint. "
                          "It can reveal repeated titles. Private windows may be indistinguishable. Exclude "
                          "the entire application to avoid recording them."),
                       page);
        privacy->setWordWrap(true);
        form->addRow(privacy);
        auto *actions = new QHBoxLayout;
        form->addRow(actions);
        actions->addWidget(button(tr("&Save layout now"), "SaveNow"));
        restore = button(tr("&Restore layout"), "RestoreNow");
        actions->addWidget(restore);
        actions->addWidget(button(tr("&Pause placement"), "Pause"));
        form->addRow(button(tr("Resume &capture"), "ResumeCapture"));
        form->addRow(button(tr("&Forget stored layouts"), "Forget"));

        auto *review = new QWidget(tabs);
        tabs->addTab(review, tr("Re&view and diagnostics"));
        auto *detail = new QFormLayout(review);
        report = new QPlainTextEdit(review);
        report->setReadOnly(true);
        detail->addRow(tr("&Results"), report);
        current = new QComboBox(review);
        target = new QComboBox(review);
        detail->addRow(tr("&Ambiguous window"), current);
        detail->addRow(tr("Saved &destination"), target);
        assign = button(tr("Assign selected &window"), "Assign");
        detail->addRow(assign);
        detail->addRow(button(tr("Re&fresh"), "Status"));
        banner = new QLabel(widget());
        banner->setWordWrap(true);
        banner->setTextFormat(Qt::PlainText);
        container->addWidget(banner);
        connect(automatic, &QCheckBox::toggled, this, &Settings::edited);
        connect(delay, &QSpinBox::valueChanged, this, &Settings::edited);
        connect(excluded, &QLineEdit::textEdited, this, &Settings::edited);
        connect(hints, &QLineEdit::textEdited, this, &Settings::edited);
        load();
    }
    /// Load saved preferences on the GUI thread. Missing settings use privacy-preserving defaults.
    void load() override
    {
        QSettings s("KWorkspaceRecall", "Service");
        automatic->setChecked(s.value("Automatic", false).toBool());
        delay->setValue(s.value("WaitMs", 15000).toInt());
        excluded->setText(s.value("Exclude").toStringList().join(", "));
        hints->setText(s.value("Hints").toStringList().join(", "));
        refresh();
        setNeedsSave(false);
    }
    /// Persist preferences and request a fresh enumeration. Disk errors leave Apply enabled for retry.
    void save() override
    {
        QSettings s("KWorkspaceRecall", "Service");
        s.setValue("Automatic", automatic->isChecked());
        s.setValue("WaitMs", delay->value());
        s.setValue("Exclude", excluded->text().split(',', Qt::SkipEmptyParts));
        s.setValue("Hints", hints->text().split(',', Qt::SkipEmptyParts));
        s.sync();
        if (s.status() != QSettings::NoError) {
            banner->setText(tr("Could not save preferences."));
            return;
        }
        call("Reload");
        refresh();
        setNeedsSave(false);
    }
    /// Stage observation-only defaults. Leave explicit exclusions in place to avoid silently broadening capture.
    void defaults() override
    {
        automatic->setChecked(false);
        delay->setValue(15000);
        hints->clear();
        edited();
    }

  private:
    /// Mark unsaved GUI changes without writing any preference.
    void edited()
    {
        setNeedsSave(true);
    }
    /// Create an accessible labeled action linked to a fixed method name. Ownership passes to the parent widget.
    QPushButton *button(QString label, QString method)
    {
        auto *b = new QPushButton(label, widget());
        b->setProperty("command", method);
        connect(b, &QPushButton::clicked, this, &Settings::execute);
        return b;
    }
    /// Send the named helper action with optional arguments. Return a D-Bus error if offline or after 800 ms.
    QDBusMessage call(const QString &method, const QVariantList &args = {})
    {
        auto message = QDBusMessage::createMethodCall(Restore::Service, Restore::Path, Restore::Api, method);
        message.setArguments(args);
        message.setAutoStartService(false);
        return QDBusConnection::sessionBus().call(message, QDBus::Block, 800);
    }
    /// Dispatch only button-owned actions. Confirm deletion and explicit assignments before changing state.
    void execute()
    {
        auto method = sender()->property("command").toString();
        if (method == "Status") {
            refresh();
            return;
        }
        if (method == "Forget" &&
            QMessageBox::question(widget(), tr("Forget layouts"),
                                  tr("Delete every stored layout and pause recording?"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        QVariantList args;
        if (method == "Assign") {
            if (QMessageBox::question(widget(), tr("Assign window"),
                                      tr("Move the selected window to this destination?")) !=
                QMessageBox::Yes)
                return;
            args = {current->currentData(), target->currentData()};
        }
        auto result = call(method, args);
        if (method == "Pause" || method == "Forget")
            automatic->setChecked(false);
        refresh();
        if (result.type() == QDBusMessage::ErrorMessage ||
            (!result.arguments().empty() && !result.arguments().first().toBool()))
            banner->setText(tr("The helper could not complete this action. Check the session and review the "
                               "latest inventory."));
    }
    /// Format an application, desktop list and frame for local review. Never display a raw title.
    QString describe(QJsonObject row) const
    {
        QStringList names;
        for (auto id : row.value("desktops").toArray())
            names.append(desktops.value(id.toString()).toString(id.toString()));
        auto r = row.value("frame").toArray();
        return tr("%1 · %2 · (%3, %4) %5 × %6")
            .arg(row.value("app").toString(), names.empty() ? tr("All desktops") : names.join(", "))
            .arg(r.at(0).toDouble())
            .arg(r.at(1).toDouble())
            .arg(r.at(2).toDouble())
            .arg(r.at(3).toDouble());
    }
    /// Populate the review lists from a bounded service request. Fail closed on missing or invalid status.
    void refresh()
    {
        auto state = Restore::unpack(call("Status").arguments().value(0).toByteArray());
        bool armed = state.value("armed").toBool();
        automatic->setEnabled(armed);
        restore->setEnabled(armed);
        current->clear();
        target->clear();
        report->clear();
        desktops = state.value("names").toObject();
        auto windows = state.value("windows").toObject();
        for (auto i = windows.begin(); i != windows.end(); ++i) {
            auto row = i.value().toObject();
            auto reason = row.value("reason").toString();
            report->appendPlainText(describe(row) + " — " + reason);
            if (reason == "ambiguous")
                current->addItem(describe(row), i.key());
        }
        auto saved = state.value("targets").toObject();
        for (auto i = saved.begin(); i != saved.end(); ++i)
            if (!i.value().toObject().value("claimed").toBool())
                target->addItem(describe(i.value().toObject()), i.key());
        assign->setEnabled(armed && current->count() && target->count());
        QString mode = state.isEmpty()                       ? tr("Helper offline")
                       : state.value("error").toBool()       ? tr("Storage error")
                       : state.value("suspended").toBool()   ? tr("Recording paused")
                       : !state.value("configured").toBool() ? tr("Waiting for KWin")
                       : state.value("frozen").toBool()      ? tr("Saving session")
                       : state.value("automatic").toBool()   ? tr("Automatic placement")
                                                             : tr("Observation only");
        if (state.value("conflict").toBool())
            mode = tr("Competing script or script state unknown");
        if (state.value("protected").toBool())
            mode += tr(" · Source protected");
        if (state.value("incomplete").toBool())
            mode += tr(" · Waiting for ordinary frames");
        banner->setText(tr("%1 · Source %2 · Last save %3 · Missing %4 · Excluded %5")
                            .arg(mode)
                            .arg(state.value("source").toInteger())
                            .arg(state.value("lastTime").toString(tr("none")))
                            .arg(state.value("missing").toInt())
                            .arg(state.value("excluded").toInt()));
    }
    QCheckBox *automatic;   ///< Opt-in, disabled outside an armed session.
    QSpinBox *delay;        ///< Bounded observation deadline.
    QLineEdit *excluded;    ///< Whole-application exclusions.
    QLineEdit *hints;       ///< Explicit title-fingerprint consent.
    QPlainTextEdit *report; ///< Keyboard-readable results.
    QComboBox *current;     ///< Ambiguous live handles.
    QComboBox *target;      ///< Unclaimed saved slots.
    QPushButton *assign;    ///< Confirmed manual assignment.
    QPushButton *restore;   ///< One-time requested run.
    QLabel *banner;         ///< Persistent status or failure explanation.
    QJsonObject desktops;   ///< Map opaque desktop IDs to human-readable names.
};
K_PLUGIN_CLASS_WITH_JSON(Settings, "Settings.json")
#include "Settings.moc"
