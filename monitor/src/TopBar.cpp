// TopBar.cpp - see TopBar.h.
#include "TopBar.h"
#include "Theme.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>

namespace arena::monitor {

namespace {

// QComboBox that paints its own chevron (the stylesheet hides the style's arrow,
// which is invisible on the dark palette with some styles).
class ComboBox : public QComboBox {
public:
    using QComboBox::QComboBox;
protected:
    void paintEvent(QPaintEvent* e) override {
        QComboBox::paintEvent(e);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(theme::textMuted, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const int x = width() - 14;
        const int y = height() / 2 - 1;
        QPainterPath chev;
        chev.moveTo(x - 4, y - 2); chev.lineTo(x, y + 2); chev.lineTo(x + 4, y - 2);
        p.drawPath(chev);
    }
};

QString rangeLabel(int sec) {
    if (sec % 86400 == 0) return QString("Last %1 hours").arg(sec / 3600);
    if (sec % 3600 == 0) return sec == 3600 ? QString("Last 1 hour") : QString("Last %1 hours").arg(sec / 3600);
    if (sec % 60 == 0) return QString("Last %1 minutes").arg(sec / 60);
    return QString("Last %1 s").arg(sec);
}
QString refreshLabel(int sec) {
    if (sec <= 0) return "Off";
    if (sec % 60 == 0) return QString("%1m").arg(sec / 60);
    return QString("%1s").arg(sec);
}
} // namespace

const QVector<int>& TopBar::rangeOptions() {
    static const QVector<int> v = {300, 900, 3600, 21600, 86400};
    return v;
}
const QVector<int>& TopBar::refreshOptions() {
    static const QVector<int> v = {0, 5, 10, 30, 60};
    return v;
}

TopBar::TopBar(QWidget* parent) : QWidget(parent) {
    setAutoFillBackground(true);
    QPalette pal = palette();
    pal.setColor(QPalette::Window, theme::pageBg);
    setPalette(pal);
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(16, 10, 16, 6);
    lay->setSpacing(8);

    auto* title = new QLabel("Arena Server Monitoring");
    title->setFont(theme::font(18, QFont::Medium));
    lay->addWidget(title);
    lay->addSpacing(16);

    auto* nodeLbl = new QLabel("Node");
    nodeLbl->setFont(theme::font(13));
    nodeLbl->setStyleSheet("color: " + theme::css(theme::textMuted) + ";");
    lay->addWidget(nodeLbl);
    node_ = new ComboBox();
    node_->setFont(theme::font(13));
    node_->setMinimumWidth(220);
    node_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    lay->addWidget(node_);
    lay->addStretch(1);

    range_ = new ComboBox();
    range_->setFont(theme::font(13));
    for (int sec : rangeOptions()) range_->addItem(QString::fromUtf8("\xE2\x8F\xB1 ") + rangeLabel(sec), sec);
    range_->setCurrentIndex(2);
    lay->addWidget(range_);

    zoomOut_ = new QToolButton();
    zoomOut_->setFont(theme::font(15));
    zoomOut_->setText(QString::fromUtf8("\xE2\x8A\x96"));         // ⊖
    zoomOut_->setToolTip("Zoom out (next larger time range)");
    zoomOut_->setFixedWidth(32);
    lay->addWidget(zoomOut_);

    refreshBtn_ = new QToolButton();
    refreshBtn_->setFont(theme::font(15));
    refreshBtn_->setText(QString::fromUtf8("\xE2\x86\xBB"));      // ↻
    refreshBtn_->setToolTip("Refresh now");
    refreshBtn_->setFixedWidth(32);
    lay->addWidget(refreshBtn_);

    refresh_ = new ComboBox();
    refresh_->setFont(theme::font(13));
    for (int sec : refreshOptions()) refresh_->addItem(refreshLabel(sec), sec);
    refresh_->setCurrentIndex(2);
    refresh_->setToolTip("Auto refresh interval");
    lay->addWidget(refresh_);

    connect(node_, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        if (idx < 0) return;
        if (node_->itemData(idx).toString() == "__add__") {
            node_->setCurrentIndex(lastNodeIndex_);
            emit addNodeRequested();
            return;
        }
        lastNodeIndex_ = idx;
        emit nodeChanged(node_->itemData(idx).toString());
    });
    connect(range_, QOverload<int>::of(&QComboBox::activated), this, [this](int) { emit rangeChanged(rangeSec()); });
    connect(refresh_, QOverload<int>::of(&QComboBox::activated), this, [this](int) { emit refreshIntervalChanged(refreshSec()); });
    connect(zoomOut_, &QToolButton::clicked, this, [this]() { if (zoomOut()) emit rangeChanged(rangeSec()); });
    connect(refreshBtn_, &QToolButton::clicked, this, &TopBar::refreshRequested);
}

void TopBar::setNodes(const QStringList& labels, const QStringList& sources, int current) {
    node_->blockSignals(true);
    node_->clear();
    for (int i = 0; i < labels.size() && i < sources.size(); ++i) node_->addItem(labels[i], sources[i]);
    if (node_->count() > 0) node_->insertSeparator(node_->count());
    node_->addItem(QString::fromUtf8("Add node\xE2\x80\xA6"), "__add__");
    if (current >= 0 && current < labels.size()) node_->setCurrentIndex(current);
    lastNodeIndex_ = node_->currentIndex();
    node_->blockSignals(false);
}

QString TopBar::currentSource() const {
    const QString s = node_->currentData().toString();
    return s == "__add__" ? QString() : s;
}

int TopBar::rangeSec() const { return range_->currentData().toInt(); }

void TopBar::setRangeSec(int sec) {
    int idx = range_->findData(sec);
    if (idx < 0) {
        // Custom value from the command line: insert in order.
        idx = 0;
        while (idx < range_->count() && range_->itemData(idx).toInt() < sec) ++idx;
        range_->insertItem(idx, QString::fromUtf8("\xE2\x8F\xB1 ") + rangeLabel(sec), sec);
    }
    range_->setCurrentIndex(idx);
}

int TopBar::refreshSec() const { return refresh_->currentData().toInt(); }

void TopBar::setRefreshSec(int sec) {
    int idx = refresh_->findData(sec);
    if (idx < 0) {
        idx = 0;
        while (idx < refresh_->count() && refresh_->itemData(idx).toInt() < sec) ++idx;
        refresh_->insertItem(idx, refreshLabel(sec), sec);
    }
    refresh_->setCurrentIndex(idx);
}

bool TopBar::zoomOut() {
    const int idx = range_->currentIndex();
    if (idx < 0 || idx + 1 >= range_->count()) return false;
    range_->setCurrentIndex(idx + 1);
    return true;
}

} // namespace arena::monitor
