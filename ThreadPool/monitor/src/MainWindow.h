// MainWindow.h - top bar + dashboard page + status bar; owns the metrics
// client, the poll timer, node persistence (QSettings) and screenshot mode.
#pragma once

#include "MetricsClient.h"

#include <QMainWindow>
#include <QStringList>

class QLabel;
class QTimer;

namespace arena::monitor {

class DashboardPage;
class TopBar;

struct Options {
    QStringList urls;               // --url (repeatable); first one is selected
    QString fixture;                // --fixture <file>
    int rangeSec = 3600;            // --range
    int refreshSec = 10;            // --refresh (0 = off)
    bool expandAll = false;         // --expand-all
    QString screenshot;             // --screenshot <png>
    int width = 1500;               // --width
    int height = 1300;              // --height
};

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const Options& options, QWidget* parent = nullptr);

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void loadNodes();
    void saveNodes();
    void applyNodeList();
    void selectSource(const QString& source);
    void startTimer();
    void poll();
    void onUpdated();
    void onFailed(const QString& error);
    void onAddNode();
    void updatePoints(bool refetch);
    void takeScreenshot();

    Options opt_;
    MetricsClient* client_ = nullptr;
    TopBar* topBar_ = nullptr;
    DashboardPage* page_ = nullptr;
    QTimer* timer_ = nullptr;
    QTimer* resizeTimer_ = nullptr;
    QLabel* nodeLabel_ = nullptr;
    QLabel* hostLabel_ = nullptr;
    QLabel* updatedLabel_ = nullptr;
    QLabel* errorLabel_ = nullptr;
    QStringList nodes_;             // persisted node URLs
    QString current_;               // selected source
    int lastPoints_ = 0;
    bool screenshotDone_ = false;
};

} // namespace arena::monitor
