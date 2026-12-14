// RowHeader.cpp - see RowHeader.h.
#include "widgets/RowHeader.h"
#include "Theme.h"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

namespace arena::monitor {

RowHeader::RowHeader(const QString& title, int panelCount, bool open, QWidget* parent)
    : QWidget(parent), title_(title), count_(panelCount), open_(open) {
    setFixedHeight(32);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void RowHeader::setOpen(bool open) {
    if (open_ == open) return;
    open_ = open;
    update();
    emit toggled(open_);
}

void RowHeader::setPanelCount(int n) {
    count_ = n;
    update();
}

void RowHeader::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (hover_) p.fillRect(rect(), theme::hoverBg);

    // Chevron: "›" when collapsed, "⌄" when open (drawn as strokes so every font works).
    const int cy = height() / 2;
    QPen pen(theme::text, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    QPainterPath chev;
    if (open_) {
        chev.moveTo(10, cy - 2); chev.lineTo(14, cy + 2); chev.lineTo(18, cy - 2);
    } else {
        chev.moveTo(12, cy - 4); chev.lineTo(16, cy); chev.lineTo(12, cy + 4);
    }
    p.drawPath(chev);

    const QFont tf = theme::font(15, QFont::Bold);
    p.setFont(tf);
    p.setPen(theme::text);
    const QFontMetrics fm(tf);
    const int tw = fm.horizontalAdvance(title_);
    p.drawText(QRect(28, 0, tw + 4, height()), Qt::AlignLeft | Qt::AlignVCenter, title_);

    if (!open_) {
        p.setFont(theme::font(13, QFont::Normal, true));
        p.setPen(theme::textMuted);
        const QString c = QString("(%1 panel%2)").arg(count_).arg(count_ == 1 ? "" : "s");
        p.drawText(QRect(28 + tw + 12, 0, width() - (28 + tw + 12), height()), Qt::AlignLeft | Qt::AlignVCenter, c);
    }
}

void RowHeader::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) setOpen(!open_);
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
void RowHeader::enterEvent(QEnterEvent*) { hover_ = true; update(); }
#else
void RowHeader::enterEvent(QEvent*) { hover_ = true; update(); }
#endif
void RowHeader::leaveEvent(QEvent*) { hover_ = false; update(); }

} // namespace arena::monitor
