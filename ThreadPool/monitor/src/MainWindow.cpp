// MainWindow.cpp - see MainWindow.h.
#include "MainWindow.h"
#include "DashboardPage.h"
#include "Theme.h"
#include "TopBar.h"

#include <QApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QSettings>
#include <QStatusBar>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdio>

namespace arena::monitor {

namespace {
QString normalizeUrl(QString u) {
    u = u.trimmed();
    if (u.isEmpty()) return u;
    if (!u.contains("://")) u.prepend("http://");
    while (u.endsWith('/')) u.chop(1);
    return u;
}
} // namespace

MainWindow::MainWindow(const Options& options, QWidget* parent) : QMainWindow(parent), opt_(options) {
    setWindowTitle("Arena Server Monitoring");
    resize(opt_.width, opt_.height);

    client_ = new MetricsClient(this);
    connect(client_, &MetricsClient::updated, this, &MainWindow::onUpdated);
    connect(client_, &MetricsClient::failed, this, &MainWindow::onFailed);

    auto* central = new QWidget(this);
    central->setAutoFillBackground(true);
    QPalette pal = central->palette();
    pal.setColor(QPalette::Window, theme::pageBg);
    central->setPalette(pal);
    auto* lay = new QVBoxLayout(central);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    topBar_ = new TopBar(central);
    page_ = new DashboardPage(central);
    lay->addWidget(topBar_);
    lay->addWidget(page_, 1);
    setCentralWidget(central);

    nodeLabel_ = new QLabel();
    hostLabel_ = new QLabel();
    updatedLabel_ = new QLabel();
    errorLabel_ = new QLabel();
    errorLabel_->setStyleSheet("color: " + theme::css(theme::errorText) + "; font-weight: 600;");
    for (QLabel* l : {nodeLabel_, hostLabel_, updatedLabel_, errorLabel_}) l->setFont(theme::font(12));
    statusBar()->addWidget(nodeLabel_);
    statusBar()->addWidget(hostLabel_);
    statusBar()->addWidget(updatedLabel_);
    statusBar()->addWidget(errorLabel_, 1);
    statusBar()->setSizeGripEnabled(false);

    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &MainWindow::poll);
    resizeTimer_ = new QTimer(this);
    resizeTimer_->setSingleShot(true);
    connect(resizeTimer_, &QTimer::timeout, this, [this]() { updatePoints(true); });

    connect(topBar_, &TopBar::nodeChanged, this, &MainWindow::selectSource);
    connect(topBar_, &TopBar::addNodeRequested, this, &MainWindow::onAddNode);
    connect(topBar_, &TopBar::rangeChanged, this, [this](int sec) {
        client_->setRange(sec);
        updatePoints(false);
        poll();
    });
    connect(topBar_, &TopBar::refreshIntervalChanged, this, [this](int) { startTimer(); });
    connect(topBar_, &TopBar::refreshRequested, this, &MainWindow::poll);

    page_->setExpandAll(opt_.expandAll);
    topBar_->setRangeSec(opt_.rangeSec);
    topBar_->setRefreshSec(opt_.refreshSec);
    client_->setRange(topBar_->rangeSec());

    loadNodes();
    applyNodeList();
    startTimer();
    QTimer::singleShot(0, this, [this]() { updatePoints(false); poll(); });
}

void MainWindow::loadNodes() {
    QSettings s("Arena", "Monitor");
    nodes_ = s.value("nodes").toStringList();
    QString saved = s.value("currentNode").toString();
    for (const QString& u : opt_.urls) {
        const QString n = normalizeUrl(u);
        if (!n.isEmpty() && !nodes_.contains(n)) nodes_.push_back(n);
    }
    if (nodes_.isEmpty() && opt_.fixture.isEmpty()) nodes_.push_back("http://127.0.0.1:8080");

    if (!opt_.fixture.isEmpty()) current_ = "file:" + QFileInfo(opt_.fixture).absoluteFilePath();
    else if (!opt_.urls.isEmpty()) current_ = normalizeUrl(opt_.urls.first());
    else if (nodes_.contains(saved)) current_ = saved;
    else current_ = nodes_.value(0);
    saveNodes();
}

void MainWindow::saveNodes() {
    QSettings s("Arena", "Monitor");
    s.setValue("nodes", nodes_);
    if (!current_.startsWith("file:")) s.setValue("currentNode", current_);
}

void MainWindow::applyNodeList() {
    QStringList labels, sources;
    if (!opt_.fixture.isEmpty()) {
        labels << "Fixture: " + QFileInfo(opt_.fixture).fileName();
        sources << "file:" + QFileInfo(opt_.fixture).absoluteFilePath();
    }
    for (const QString& n : nodes_) { labels << n; sources << n; }
    int cur = sources.indexOf(current_);
    if (cur < 0) cur = 0;
    topBar_->setNodes(labels, sources, cur);
    current_ = sources.value(cur);
    client_->setSource(current_);
    nodeLabel_->setText("Node: " + (current_.startsWith("file:") ? labels.value(cur) : current_));
}

void MainWindow::selectSource(const QString& source) {
    if (source.isEmpty() || source == current_) return;
    current_ = source;
    client_->setSource(current_);
    nodeLabel_->setText("Node: " + (current_.startsWith("file:") ? topBar_->currentSource() : current_));
    hostLabel_->clear();
    errorLabel_->clear();
    saveNodes();
    poll();
}

void MainWindow::onAddNode() {
    bool ok = false;
    const QString text = QInputDialog::getText(this, "Add node", "Dashboard URL of the node (http://host:port):",
                                               QLineEdit::Normal, "http://", &ok);
    if (!ok) return;
    const QString url = normalizeUrl(text);
    if (url.isEmpty() || !QUrl(url).isValid()) return;
    if (!nodes_.contains(url)) nodes_.push_back(url);
    current_ = url;
    saveNodes();
    applyNodeList();
    poll();
}

void MainWindow::startTimer() {
    const int sec = topBar_->refreshSec();
    timer_->stop();
    if (sec > 0) timer_->start(sec * 1000);
}

void MainWindow::updatePoints(bool refetch) {
    const int points = std::clamp(page_->plotWidthHint() / 2, 50, 2000);
    const bool changed = lastPoints_ == 0 || std::abs(points - lastPoints_) > lastPoints_ / 4;
    lastPoints_ = points;
    client_->setPoints(points);
    if (refetch && changed && !client_->isFixture()) poll();
}

void MainWindow::poll() {
    client_->refresh();
}

void MainWindow::onUpdated() {
    const MetricsData& d = client_->data();
    page_->setData(d, client_->range());
    QString host = d.hostname;
    if (!d.os.isEmpty()) host += (host.isEmpty() ? "" : " / ") + d.os;
    if (!d.role.isEmpty()) host += QString("  [%1%2]").arg(d.role, d.node.isEmpty() || d.node == d.role ? QString() : " " + d.node);
    if (!d.version.isEmpty()) host += "  v" + d.version;
    hostLabel_->setText(host);
    updatedLabel_->setText("Updated " + QDateTime::currentDateTime().toString("HH:mm:ss"));
    errorLabel_->clear();
    if (!opt_.screenshot.isEmpty() && !screenshotDone_) {
        screenshotDone_ = true;
        QTimer::singleShot(250, this, &MainWindow::takeScreenshot);
    }
}

void MainWindow::onFailed(const QString& error) {
    errorLabel_->setText(error);
    if (!opt_.screenshot.isEmpty() && !screenshotDone_) {
        screenshotDone_ = true;
        std::fprintf(stderr, "arena_monitor: %s\n", qPrintable(error));
        QTimer::singleShot(250, this, &MainWindow::takeScreenshot);
    }
}

void MainWindow::takeScreenshot() {
    QApplication::processEvents();
    const QPixmap pm = grab();
    const bool ok = pm.save(opt_.screenshot, "PNG");
    std::fprintf(stderr, "arena_monitor: screenshot %s -> %s (%dx%d)\n", ok ? "saved" : "FAILED",
                 qPrintable(opt_.screenshot), pm.width(), pm.height());
    QApplication::exit(ok ? 0 : 2);
}

void MainWindow::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);
    resizeTimer_->start(400);
}

} // namespace arena::monitor
