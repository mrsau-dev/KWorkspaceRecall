/** @file Fixture.cpp
 * @brief Synthetic Qt surfaces. No third-party application, private title or network is needed.
 */
#include <QGuiApplication>
#include <QPainter>
#include <QRasterWindow>
#include <QTimer>
#include <memory>
#include <vector>

/// One test surface. Window operations belong to the GUI thread.
class Client final : public QRasterWindow
{
  public:
    /// Create a labeled surface of a known size. The platform may constrain its final decorated frame.
    explicit Client(int label) : number(label)
    {
        resize(500, 320);
        refreshTitle();
    }
    /// Restore the synthetic title on the GUI thread. Used to simulate a late identity.
    void refreshTitle()
    {
        const auto document = qEnvironmentVariable("WR_DOCUMENT");
        setTitle(QString("Synthetic-%1").arg(number) +
                 (document.isEmpty() ? QString() : " — " + document + " — Editor"));
    }

  private:
    /// Paint a visible test card on exposure. Qt handles lost buffers by requesting another repaint.
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(QRect(QPoint(), size()), QColor::fromHsv((number * 31) % 360, 145, 135));
        p.setPen(Qt::white);
        p.drawText(QRect(QPoint(), size()), Qt::AlignCenter, title());
    }
    int number; ///< Independent test label, unrelated to creation order or KWin IDs.
};

/// Show numeric command-line labels on the GUI thread. Return 2 on invalid input, otherwise Qt's exit status.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    // Give separate fixture processes independent app identities without relying on window titles.
    app.setDesktopFileName(qEnvironmentVariable("WR_FIXTURE_APP", "org.example.restorefixture"));
    std::vector<std::unique_ptr<Client>> windows;
    for (const auto &arg : app.arguments().mid(1)) {
        bool ok = false;
        int label = arg.toInt(&ok);
        if (!ok || label < 0 || label > 99)
            return 2;
        auto client = std::make_unique<Client>(label);
        if (qEnvironmentVariableIsSet("LATE") && label == 2) {
            client->setTitle("Loading");
            QTimer::singleShot(320, client.get(), &Client::refreshTitle);
        }
        if (qEnvironmentVariableIsSet("AMBIGUOUS"))
            client->setTitle("Shared");
        client->show();
        windows.emplace_back(std::move(client));
    }
    return windows.empty() ? 2 : app.exec();
}
