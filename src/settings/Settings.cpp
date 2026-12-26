/** @file Settings.cpp
 * @brief Native KDE controls for session saving, window review and privacy.
 * All widgets, helper requests and callbacks belong to the settings GUI thread.
 * No window-manager objects or layout database connections cross this boundary.
 */
#include "ipc/Protocol.h"
#include <KCModule>
#include <KPluginFactory>
#include <QCheckBox>
#include <QComboBox>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QStyle>
#include <QTabWidget>
#include <QTextDocument>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

/// Show whole seconds compactly while preserving every millisecond of existing user preferences.
class Seconds final : public QDoubleSpinBox
{
  public:
    /// Format a bounded seconds value for the current locale. No side effects or failure result.
    QString textFromValue(double value) const override
    {
        const auto ms = qRound(value * 1000);
        const int digits = ms % 1000 == 0 ? 0 : ms % 100 == 0 ? 1 : ms % 10 == 0 ? 2 : 3;
        return locale().toString(value, 'f', digits);
    }
};

/// KCM entry point. Preferences can be staged offline. Only a current helper can perform live actions.
class Settings final : public KCModule
{
    Q_OBJECT
  public:
    /// Build the panel owned by the supplied KDE host. Missing helper or icons leave usable preferences.
    Settings(QObject *parent, const KPluginMetaData &data) : KCModule(parent, data)
    {
        auto *container = new QVBoxLayout(widget());
        container->setSpacing(12);
        auto *header = new QHBoxLayout;
        auto *icon = new QLabel;
        icon->setPixmap(QIcon::fromTheme("preferences-desktop-virtual").pixmap(40));
        header->addWidget(icon);
        header->addSpacing(6);
        auto *identity = new QVBoxLayout;
        identity->setSpacing(2);
        auto *title = label(tr("KWorkspaceRecall"), true);
        auto font = title->font();
        font.setPointSizeF(font.pointSizeF() * 1.35);
        title->setFont(font);
        identity->addWidget(title);
        mode = label({});
        identity->addWidget(mode);
        header->addLayout(identity, 1);
        header->addWidget(button(tr("Re&fresh"), "Status", "view-refresh"));
        container->addLayout(header);
        tabs = new QTabWidget;
        container->addWidget(tabs, 1);
        sessionPage();
        windowsPage();
        appsPage();
        historyPage();
        privacyPage();
        banner = label({});
        banner->hide();
        container->addWidget(banner);
        connect(saveOnExit, &QCheckBox::toggled, this, &Settings::edited);
        connect(automatic, &QCheckBox::toggled, this, &Settings::edited);
        connect(retry, &QCheckBox::toggled, this, &Settings::edited);
        connect(automatic, &QCheckBox::toggled, retry, &QWidget::setEnabled);
        connect(automatic, &QCheckBox::toggled, launchApps, &QWidget::setEnabled);
        connect(launchApps, &QListWidget::itemChanged, this, &Settings::edited);
        connect(automatic, &QCheckBox::toggled, delay, &QWidget::setEnabled);
        connect(delay, &QDoubleSpinBox::valueChanged, this, &Settings::edited);
        connect(excluded, &QLineEdit::textEdited, this, &Settings::edited);
        connect(hints, &QLineEdit::textEdited, this, &Settings::edited);
        connect(tabs, &QTabWidget::currentChanged, this, &Settings::refresh);
        connect(report, &QTreeWidget::itemSelectionChanged, this, &Settings::destinations);
        connect(saves, &QTreeWidget::itemSelectionChanged, this, &Settings::preview);
        connect(&recheck, &QTimer::timeout, this, &Settings::refresh);
        recheck.setSingleShot(true);
        load();
    }

    /// Read per-account preferences into the controls. Absent keys use automatic session defaults.
    void load() override
    {
        QSettings s("KWorkspaceRecall", "Service");
        saveOnExit->setChecked(s.value("SaveOnExit", true).toBool());
        automatic->setChecked(s.value("Automatic", true).toBool());
        retry->setChecked(s.value("RetryFailedLaunches", true).toBool());
        retry->setEnabled(automatic->isChecked());
        launchApps->setEnabled(automatic->isChecked());
        populateApps(s.value("LaunchApps").toStringList());
        delay->setValue(s.value("WaitMs", 15000).toInt() / 1000.0);
        delay->setEnabled(automatic->isChecked());
        excluded->setText(s.value("Exclude").toStringList().join(", "));
        hints->setText(s.value("Hints").toStringList().join(", "));
        banner->hide();
        refresh();
        setNeedsSave(false);
    }

    /// Write the staged preferences and reload the helper. Leave Apply enabled on disk failure.
    void save() override
    {
        QSettings s("KWorkspaceRecall", "Service");
        s.setValue("SaveOnExit", saveOnExit->isChecked());
        s.setValue("Automatic", automatic->isChecked());
        s.setValue("RetryFailedLaunches", retry->isChecked());
        s.setValue("LaunchApps", approvals());
        s.setValue("WaitMs", qRound(delay->value() * 1000));
        s.setValue("Exclude", excluded->text().split(',', Qt::SkipEmptyParts));
        s.setValue("Hints", hints->text().split(',', Qt::SkipEmptyParts));
        s.sync();
        if (s.status() != QSettings::NoError) {
            message(tr("Could not save preferences. Check your configuration directory."));
            return;
        }
        setNeedsSave(false);
        if (call("Reload").type() == QDBusMessage::ErrorMessage)
            message(tr("Preferences saved. They will take effect when the helper starts."));
        else {
            banner->hide();
            // The bridge acknowledges a new privacy policy on a subsequent inventory.
            recheck.start(400);
        }
    }

    /// Stage automatic defaults without writing files, resuming capture or clearing exclusions. Cannot fail.
    void defaults() override
    {
        saveOnExit->setChecked(true);
        automatic->setChecked(true);
        retry->setChecked(true);
        delay->setValue(15);
        hints->clear();
        populateApps({});
        edited();
    }

  private:
    /// Allocate a wrapping, optionally bold plain-text label. The receiving layout owns it. No I/O.
    static QLabel *label(const QString &text, bool bold = false)
    {
        auto *result = new QLabel(text);
        result->setTextFormat(Qt::PlainText);
        result->setWordWrap(true);
        if (bold) {
            auto f = result->font();
            f.setBold(true);
            result->setFont(f);
        }
        return result;
    }

    /// Add a scrollable tab with the given title. Return its owned layout. Qt handles small host windows.
    QVBoxLayout *page(const QString &name)
    {
        auto *area = new QScrollArea;
        area->setFrameShape(QFrame::NoFrame);
        area->setWidgetResizable(true);
        auto *body = new QWidget;
        area->setWidget(body);
        body->setAutoFillBackground(false);
        tabs->addTab(area, name);
        auto *layout = new QVBoxLayout(body);
        layout->setContentsMargins(14, 14, 14, 14);
        layout->setSpacing(14);
        return layout;
    }

    /// Add a palette-aware group to its parent layout. Return the owned content layout. No I/O or rejection.
    static QVBoxLayout *group(QVBoxLayout *parent)
    {
        auto *box = new QFrame;
        box->setObjectName("section");
        box->setStyleSheet("QFrame#section { background: palette(base); border: 1px solid palette(midlight); "
                           "border-radius: 8px; }");
        parent->addWidget(box);
        auto *layout = new QVBoxLayout(box);
        layout->setContentsMargins(16, 14, 16, 14);
        layout->setSpacing(8);
        return layout;
    }

    /// Add a bold checkbox with explanatory text to the supplied group. Return its owned control. No I/O.
    static QCheckBox *option(QVBoxLayout *parent, const QString &title, const QString &explanation)
    {
        auto *check = new QCheckBox(title);
        auto f = check->font();
        f.setBold(true);
        check->setFont(f);
        check->setAccessibleDescription(explanation);
        parent->addWidget(check);
        auto *detail = label(explanation);
        detail->setIndent(check->style()->pixelMetric(QStyle::PM_IndicatorWidth) +
                          check->style()->pixelMetric(QStyle::PM_CheckBoxLabelSpacing));
        parent->addWidget(detail);
        return check;
    }

    /// Populate the session tab and manual controls. Uses only local widgets and cannot trigger an action.
    void sessionPage()
    {
        auto *layout = page(tr("&Session"));
        enable = button(tr("&Enable for this account"), "Enable", "system-run");
        layout->addWidget(enable, 0, Qt::AlignLeft);
        auto *preferences = group(layout);
        saveOnExit = option(preferences, tr("Save layout on &logout or shutdown"),
                            tr("Remember window sizes, positions, tiles, screens and virtual desktops."));
        saveOnExit->setObjectName("SaveOnExit");
        auto *line = new QFrame;
        line->setFrameShape(QFrame::HLine);
        preferences->addSpacing(4);
        preferences->addWidget(line);
        preferences->addSpacing(4);
        automatic = option(preferences, tr("&Restore windows at login"),
                           tr("Place windows as Plasma or your applications reopen them."));
        automatic->setObjectName("Automatic");
        auto *wait = new QHBoxLayout;
        delay = new Seconds;
        delay->setDecimals(3);
        delay->setRange(.5, 60);
        delay->setSingleStep(.5);
        delay->setSuffix(tr(" s"));
        delay->setToolTip(
            tr("Ready apps restore independently. This is the time allowed for late windows or screens."));
        auto *caption = new QLabel(tr("Maximum &wait"));
        caption->setBuddy(delay);
        wait->addSpacing(automatic->style()->pixelMetric(QStyle::PM_IndicatorWidth) +
                         automatic->style()->pixelMetric(QStyle::PM_CheckBoxLabelSpacing));
        wait->addWidget(caption);
        wait->addWidget(delay);
        wait->addStretch();
        preferences->addLayout(wait);
        retry = new QCheckBox(tr("Retry apps that &fail to start at login"));
        retry->setObjectName("RetryFailedLaunches");
        retry->setToolTip(
            tr("Retry a failed launch once if the saved app has not opened. Apps you close stay closed."));
        preferences->addWidget(retry);
        auto *snapshot = group(layout);
        snapshot->addWidget(label(tr("Saved layout"), true));
        saved = label({});
        snapshot->addWidget(saved);
        auto *actions = new QHBoxLayout;
        saveNow = button(tr("Save &now"), "SaveNow", "document-save");
        restore = button(tr("Rest&ore now"), "RestoreNow", "document-revert");
        actions->addWidget(saveNow);
        actions->addWidget(restore);
        actions->addStretch();
        snapshot->addLayout(actions);
        layout->addStretch();
    }

    /// Add a sortable window list and compatible destinations. No helper calls until the first refresh.
    void windowsPage()
    {
        auto *review = new QWidget;
        tabs->addTab(review, tr("W&indows"));
        auto *layout = new QVBoxLayout(review);
        layout->setContentsMargins(14, 14, 14, 14);
        layout->setSpacing(10);
        auto *tools = new QHBoxLayout;
        counts = label({});
        tools->addWidget(counts, 1);
        pause = button(tr("&Pause placement"), "Pause", "media-playback-pause");
        tools->addWidget(pause);
        layout->addLayout(tools);
        report = new QTreeWidget;
        report->setObjectName("Windows");
        report->setAccessibleName(tr("Open windows and placement results"));
        report->setColumnCount(3);
        report->setHeaderLabels({tr("Application"), tr("Desktop"), tr("Placement")});
        report->setRootIsDecorated(false);
        report->setAlternatingRowColors(true);
        report->setSortingEnabled(true);
        report->sortByColumn(0, Qt::AscendingOrder);
        report->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        report->header()->setSectionResizeMode(1, QHeaderView::Interactive);
        report->header()->setSectionResizeMode(2, QHeaderView::Stretch);
        report->header()->setStretchLastSection(false);
        layout->addWidget(report, 1);
        detail = label({});
        layout->addWidget(detail);
        auto *choice = new QHBoxLayout;
        target = new QComboBox;
        target->setAccessibleName(tr("Matching saved destination"));
        target->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        target->setMinimumContentsLength(10);
        choice->addWidget(target, 1);
        assign = button(tr("&Assign window…"), "Assign", "window-duplicate");
        choice->addWidget(assign);
        layout->addLayout(choice);
    }

    /// Build a checkable list of saved and open applications. The empty list permits no new launches.
    void appsPage()
    {
        auto *layout = page(tr("&Apps"));
        layout->addWidget(label(tr("Open missing apps at login"), true));
        layout->addWidget(label(tr("Choose which apps to start if Plasma skips them. Only apps in the saved "
                                   "layout with a matching installed launcher can start. Each opens once, "
                                   "without document arguments. Exclusions take priority.")));
        launchApps = new QListWidget;
        launchApps->setObjectName("LaunchApps");
        launchApps->setAccessibleName(tr("Apps allowed to start at login"));
        launchApps->setAlternatingRowColors(true);
        launchApps->setMinimumHeight(120);
        layout->addWidget(launchApps, 1);
        layout->addWidget(label(tr("Requires Restore windows at login in Session. Retrying a failed Plasma "
                                   "launch is a separate setting.")));
    }

    /// Read checked IDs, including approved apps that are currently closed. Empty means no consent.
    QStringList approvals() const
    {
        QStringList ids;
        for (int i = 0; i < launchApps->count(); ++i)
            if (launchApps->item(i)->checkState() == Qt::Checked)
                ids.append(launchApps->item(i)->text());
        return ids;
    }

    /// Merge the given consent list with visible app IDs without triggering edits. Retain staged
    /// choices across helper outages. A missing inventory contributes no applications.
    void populateApps(const QStringList &approved)
    {
        const QSignalBlocker guard(launchApps);
        auto ids = approved;
        for (const auto &rows : {windows, targets})
            for (const auto &row : rows)
                ids.append(row.toObject().value("app").toString());
        ids.removeAll(QString());
        ids.removeDuplicates();
        ids.sort();
        launchApps->clear();
        for (const auto &id : ids) {
            auto *item = new QListWidgetItem(id, launchApps);
            item->setCheckState(approved.contains(id) ? Qt::Checked : Qt::Unchecked);
        }
    }

    /// Build the local history browser and confirmation button. Does not query or change saved layouts.
    void historyPage()
    {
        auto *layout = page(tr("&History"));
        historyTab = tabs->count() - 1;
        layout->addWidget(label(tr("Saved layouts"), true));
        saves = new QTreeWidget;
        saves->setObjectName("Layouts");
        saves->setAccessibleName(tr("Recent saved layouts"));
        saves->setHeaderLabels({tr("Saved"), tr("Source"), tr("Windows")});
        saves->setRootIsDecorated(false);
        saves->setAlternatingRowColors(true);
        saves->header()->setStretchLastSection(false);
        saves->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        saves->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        saves->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        saves->setMinimumHeight(110);
        layout->addWidget(saves, 1);
        summary = label({});
        layout->addWidget(summary);
        restoreSave = button(tr("Restore selected &layout…"), "RestoreRevision", "document-revert");
        layout->addWidget(restoreSave, 0, Qt::AlignLeft);
        layout->addWidget(
            label(tr("Only matching open windows will move. The latest save stays available.")));
        restoreSave->setEnabled(false);
    }

    /// Show the selected revision's redacted application and desktop list. Disable empty or offline actions.
    void preview()
    {
        const auto *selectedRow = saves->currentItem();
        QStringList entries;
        if (selectedRow && selectedRow->isSelected()) {
            for (const auto &value : selectedRow->data(0, Qt::UserRole + 1).toJsonArray()) {
                const auto row = value.toObject();
                const auto names = row.value("desktops").toArray().toVariantList();
                QStringList labels;
                for (const auto &name : names)
                    labels.append(name.toString());
                entries.append(tr("%1  ·  %2")
                                   .arg(row.value("app").toString(),
                                        labels.isEmpty() ? tr("All desktops") : labels.join(", ")));
            }
        }
        entries.sort();
        summary->setText(entries.isEmpty() ? tr("No saved windows to show.") : entries.join("\n"));
        restoreSave->setEnabled(canMove && !windows.isEmpty() && !entries.isEmpty());
    }

    /// Read bounded history only while the tab is visible. Preserve the selected ID across updates.
    /// A failed request clears old previews and disables restore, including on mixed-version upgrades.
    void refreshHistory()
    {
        const QSignalBlocker guard(saves);
        const auto previous =
            saves->currentItem() ? saves->currentItem()->data(0, Qt::UserRole).toLongLong() : 0;
        saves->clear();
        const auto data = Restore::unpack(call("Layouts").arguments().value(0).toByteArray());
        QTreeWidgetItem *selection = nullptr;
        for (const auto &value : data.value("layouts").toArray()) {
            const auto row = value.toObject();
            const auto date = QDateTime::fromString(row.value("time").toString(), Qt::ISODateWithMs);
            const auto id = row.value("id").toInteger();
            const auto entries = row.value("windows").toArray();
            const auto reason = row.value("reason").toString();
            const auto kind = reason == "manual" ? tr("Manual")
                              : reason == "exit" ? tr("Session end")
                                                 : tr("Earlier");
            auto *item = new QTreeWidgetItem(
                saves, {QLocale().toString(date.toLocalTime(), QLocale::ShortFormat) + tr("  ·  #%1").arg(id),
                        kind, QString::number(entries.size())});
            item->setData(0, Qt::UserRole, id);
            item->setData(0, Qt::UserRole + 1, entries);
            if (id == previous)
                selection = item;
        }
        saves->setCurrentItem(selection ? selection : saves->topLevelItem(0));
        preview();
        if (!data.contains("layouts"))
            summary->setText(tr("History unavailable. Check the helper after your next login."));
    }

    /// Build per-application controls and separate destructive actions. Does not collect or change user data.
    void privacyPage()
    {
        auto *layout = page(tr("Pri&vacy"));
        auto *rules = group(layout);
        excluded = new QLineEdit;
        hints = new QLineEdit;
        auto *excludeLabel = new QLabel(tr("E&xclude applications"));
        excludeLabel->setBuddy(excluded);
        rules->addWidget(excludeLabel);
        rules->addWidget(excluded);
        rules->addWidget(label(tr(
            "Skip all windows from these apps. Use comma-separated application IDs from the Windows tab.")));
        rules->addSpacing(6);
        auto *hintLabel = new QLabel(tr("Use &title matching for"));
        hintLabel->setBuddy(hints);
        rules->addWidget(hintLabel);
        rules->addWidget(hints);
        rules->addWidget(
            label(tr("Store salted fingerprints of titles and their parts. A unique project name can "
                     "identify a window after the document changes. Exclude private apps entirely.")));
        auto *history = group(layout);
        history->addWidget(label(tr("Local history"), true));
        history->addWidget(label(tr("Exclusions affect future saves. Forgetting layouts deletes existing "
                                    "history and pauses recording.")));
        auto *actions = new QHBoxLayout;
        resume = button(tr("Resume &recording"), "ResumeCapture", "media-playback-start");
        forget = button(tr("&Forget layouts…"), "Forget", "edit-delete");
        actions->addWidget(resume);
        actions->addWidget(forget);
        actions->addStretch();
        history->addLayout(actions);
        layout->addStretch();
    }

    /// Mark unsaved GUI edits. No storage access or result.
    void edited()
    {
        setNeedsSave(true);
    }

    /// Display feedback as plain text. An empty value hides the message area. No external effects.
    void message(const QString &text)
    {
        banner->setText(text);
        banner->setVisible(!text.isEmpty());
    }

    /// Return an owned action bound to a fixed method. A missing theme icon leaves the shortcut label.
    QPushButton *button(const QString &text, const QString &method, const QString &icon)
    {
        auto *b = new QPushButton(QIcon::fromTheme(icon), text, widget());
        b->setProperty("command", method);
        b->setObjectName(method);
        connect(b, &QPushButton::clicked, this, &Settings::execute);
        return b;
    }

    /// Send a helper action with optional arguments. Return a D-Bus error if offline or after 800 ms.
    QDBusMessage call(const QString &method, const QVariantList &args = {})
    {
        auto request = QDBusMessage::createMethodCall(Restore::Service, Restore::Path, Restore::Api, method);
        request.setArguments(args);
        request.setAutoStartService(false);
        return QDBusConnection::sessionBus().call(request, QDBus::Block, 800);
    }

    /// Dispatch a button request. Confirmation protects destructive actions. Report refusal without editing controls.
    void execute()
    {
        const auto method = sender()->property("command").toString();
        message({});
        if (method == "Status") {
            refresh();
            return;
        }
        if (method == "Enable") {
            if (!QProcess::startDetached("/usr/bin/kworkspacerecall", {"gui-enable"}))
                message(tr("Could not start account setup. Check the package installation."));
            else
                message(tr("After setup, select Refresh to check your session."));
            return;
        }
        if (method == "Forget" &&
            QMessageBox::question(widget(), tr("Forget layouts"),
                                  tr("Delete all saved layouts and pause recording and automatic placement?"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        QVariantList args;
        if (method == "RestoreRevision") {
            if (!saves->currentItem() || !restoreSave->isEnabled())
                return;
            const auto id = saves->currentItem()->data(0, Qt::UserRole);
            if (QMessageBox::question(
                    widget(), tr("Restore saved layout"),
                    tr("Move matching open windows to layout #%1? This can replace manual moves and "
                       "stops pending login placement. No apps will open.")
                        .arg(id.toLongLong()),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
                return;
            args = {id};
        }
        if (method == "Assign") {
            if (selected.isEmpty() || !target->currentData().isValid() ||
                QMessageBox::question(
                    widget(), tr("Assign window"), tr("Move the selected window to this destination?"),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
                return;
            args = {selected, target->currentData()};
        }
        auto result = call(method, args);
        if (result.type() == QDBusMessage::ErrorMessage ||
            (!result.arguments().empty() && !result.arguments().first().toBool())) {
            message(tr("The action could not be completed. Refresh the window list and try again."));
            return;
        }
        if (method == "Pause" || method == "Forget") {
            // The helper already persisted this choice. Keep unrelated pending edits intact.
            const QSignalBlocker guard(automatic);
            automatic->setChecked(false);
            delay->setEnabled(false);
            retry->setEnabled(false);
            launchApps->setEnabled(false);
        }
        if (method == "SaveNow")
            message(tr("Layout saved."));
        else if (method == "RestoreRevision")
            message(tr("Restore requested. Check the Windows tab for results."));
        else if (method == "RestoreNow")
            message(tr("Looking for reopened windows. Check the Windows tab for results."));
        else if (method == "Assign")
            message(tr("Assignment requested. Refresh to check the result."));
        else if (method == "ResumeCapture")
            message(tr("Recording resumed. You can turn on automatic placement in Session."));
        refresh();
        recheck.start(method == "RestoreNow" ? qRound(delay->value() * 1000) + 1100 : 500);
    }

    /// Return display names for one window. Missing names fall back to IDs. An empty list means pinned.
    QString desktopNames(const QJsonObject &row) const
    {
        QStringList names;
        for (auto id : row.value("desktops").toArray())
            names.append(desktops.value(id.toString()).toString(id.toString()));
        return names.empty() ? tr("All desktops") : names.join(", ");
    }

    /// Return a local position and size description for a row. Missing numeric fields display as zero.
    QString describe(const QJsonObject &row) const
    {
        auto r = row.value("frame").toArray();
        return tr("%1 · %2 · %3 × %4 at (%5, %6)")
            .arg(row.value("app").toString(), desktopNames(row))
            .arg(r.at(2).toDouble())
            .arg(r.at(3).toDouble())
            .arg(r.at(0).toDouble())
            .arg(r.at(1).toDouble());
    }

    /// Populate only unclaimed same-application destinations for a selected ambiguous window. Invalid selection hides actions.
    void destinations()
    {
        const auto *item = report->currentItem();
        selected = item && item->isSelected() ? item->data(0, Qt::UserRole).toString() : QString{};
        auto row = windows.value(selected).toObject();
        const bool ambiguous = row.value("reason") == "ambiguous";
        target->clear();
        if (ambiguous && canMove) {
            for (auto i = targets.begin(); i != targets.end(); ++i) {
                auto slot = i.value().toObject();
                if (!slot.value("claimed").toBool() && slot.value("app") == row.value("app"))
                    target->addItem(describe(slot), i.key());
            }
        }
        const bool available = target->count() > 0;
        assign->setVisible(available);
        assign->setEnabled(available);
        target->setVisible(available);
        detail->setText(row.isEmpty() ? tr("Select a window to see its size and position.") : describe(row));
    }

    /// Convert a helper reason to a short result. Unknown diagnostics remain readable. No I/O or side effects.
    QString resultText(QString reason) const
    {
        if (reason == "ambiguous")
            return tr("Needs review");
        if (reason == "placement verified")
            return tr("Restored");
        if (reason == "tile assigned on inactive desktop")
            return tr("Tiled on another desktop");
        if (reason == "user-controlled")
            return tr("Moved manually");
        if (reason.startsWith("dry run: "))
            return tr("Matched");
        if (reason.isEmpty())
            return tr("Waiting");
        reason[0] = reason.at(0).toUpper();
        return reason;
    }

    /// Show current helper state, including mixed-version upgrades. Invalid status yields an offline notice.
    QString statusText(const QJsonObject &state) const
    {
        if (state.isEmpty())
            return tr("Helper offline");
        if (state.value("error").toBool())
            return tr("Storage error. Check your private history directory.");
        if (state.value("suspended").toBool())
            return tr("Recording paused. Resume it in Privacy.");
        if (state.value("frozen").toBool())
            return tr("Session ending");
        if (!state.contains("saveOnExit"))
            return tr("Update installed. New settings take effect at your next login.");
        if (!state.value("configured").toBool())
            return tr("Waiting for KWin. Sign in to Plasma Wayland to finish setup.");
        if (state.value("conflict").toBool())
            return tr("Placement blocked. Check for another placement script.");
        if (state.value("incomplete").toBool())
            return tr("Waiting for normal window sizes before saving.");
        if (!state.value("armed").toBool())
            return tr("Placement unavailable in this session");
        if (!state.value("automatic").toBool())
            return tr("Automatic placement is off");
        return state.value("saveOnExit").toBool() ? tr("Automatic saving and restore are on")
                                                  : tr("Automatic saving is off");
    }

    /// Query the helper once and update live controls, timestamp and rows. Missing or malformed data disables actions.
    void refresh()
    {
        const auto state = Restore::unpack(call("Status").arguments().value(0).toByteArray());
        const bool suspended = state.value("suspended").toBool();
        const bool online =
            state.value("configured").toBool() && !suspended && !state.value("frozen").toBool();
        mode->setText(statusText(state));
        enable->setVisible(
            state.isEmpty() && qEnvironmentVariable("XDG_SESSION_TYPE") == "wayland" &&
            !QFileInfo::exists(QDir::homePath() +
                               "/.config/systemd/user/plasma-kwin_wayland.service.d/kworkspacerecall.conf"));
        windows = state.value("windows").toObject();
        targets = state.value("targets").toObject();
        populateApps(approvals());
        desktops = state.value("names").toObject();
        canMove = online && state.value("armed").toBool() && !state.value("error").toBool();
        if (tabs->currentIndex() == historyTab)
            refreshHistory();
        restore->setEnabled(canMove && !targets.empty() && !windows.empty());
        saveNow->setEnabled(online && !state.value("incomplete").toBool() && !windows.empty());
        pause->setEnabled(online && state.value("automatic").toBool());
        forget->setEnabled(!state.isEmpty() && !state.value("frozen").toBool());
        resume->setVisible(suspended);
        const auto time = QDateTime::fromString(state.value("sourceTime").toString(), Qt::ISODateWithMs);
        if (state.isEmpty())
            saved->setText(tr("Connect to the helper to check your saved layout."));
        else if (time.isValid())
            saved->setText(tr("%1 windows · %2")
                               .arg(targets.size())
                               .arg(QLocale().toString(time.toLocalTime(), QLocale::ShortFormat)));
        else
            saved->setText(tr("No layout saved yet. Open and arrange your windows to get started."));
        counts->setText(tr("%1 open · %2 missing · %3 excluded")
                            .arg(windows.size())
                            .arg(state.value("missing").toInt())
                            .arg(state.value("excluded").toInt()));
        const QSignalBlocker guard(report);
        report->clear();
        for (auto i = windows.begin(); i != windows.end(); ++i) {
            auto row = i.value().toObject();
            const auto reason = row.value("reason").toString();
            auto *item = new QTreeWidgetItem(
                report, {row.value("app").toString(), desktopNames(row), resultText(reason)});
            item->setData(0, Qt::UserRole, i.key());
            item->setToolTip(0, Qt::convertFromPlainText(describe(row)));
            item->setToolTip(2, Qt::convertFromPlainText(reason));
            if (i.key() == selected)
                report->setCurrentItem(item);
        }
        destinations();
    }

    QTabWidget *tabs;         ///< Host-owned pages, refreshed on navigation.
    QCheckBox *saveOnExit;    ///< Persist the first validated exit inventory.
    QCheckBox *automatic;     ///< Login preference, subject to both runtime gates.
    QCheckBox *retry;         ///< Allow one launch after evidence of a failed Plasma startup attempt.
    QListWidget *launchApps;  ///< Staged login permissions, persisted only on Apply.
    QDoubleSpinBox *delay;    ///< Maximum wait displayed in seconds.
    QLineEdit *excluded;      ///< Whole-application exclusions.
    QLineEdit *hints;         ///< Explicit title-fingerprint consent.
    QTreeWidget *report;      ///< Sortable current inventory.
    int historyTab = -1;      ///< Defer history reads until the browser is visible.
    QTreeWidget *saves;       ///< Newest-first revision rows with local times.
    QLabel *summary;          ///< Redacted destinations for the selected revision.
    QPushButton *restoreSave; ///< Confirm before moving any currently open windows.
    QComboBox *target;        ///< Compatible unclaimed saved slots.
    QPushButton *enable;      ///< Fresh account activation, never implicit.
    QPushButton *saveNow;     ///< Explicit complete save.
    QPushButton *assign;      ///< Confirmed manual assignment.
    QPushButton *restore;     ///< One-time bounded request.
    QPushButton *pause;       ///< Immediately stop automatic placement.
    QPushButton *forget;      ///< Confirm before clearing local history.
    QPushButton *resume;      ///< Only available when recording was suspended.
    QLabel *mode;             ///< Live helper status separate from staged edits.
    QLabel *saved;            ///< Local timestamp of the source layout.
    QLabel *counts;           ///< Open, missing and excluded counts.
    QLabel *detail;           ///< Selected window's geometry.
    QLabel *banner;           ///< Feedback from the last explicit action.
    QTimer recheck;           ///< Bounded follow-up after an asynchronous refresh.
    QJsonObject desktops;     ///< Human-readable desktop names.
    QJsonObject windows;      ///< Redacted live rows.
    QJsonObject targets;      ///< Saved slots available to the current policy.
    QString selected;         ///< Ephemeral handle of the selected row.
    bool canMove = false;     ///< Both configuration and runtime checks are required.
};
K_PLUGIN_CLASS_WITH_JSON(Settings, "Settings.json")
#include "Settings.moc"
