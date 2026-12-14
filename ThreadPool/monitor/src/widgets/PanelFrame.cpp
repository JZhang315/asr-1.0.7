// PanelFrame.cpp - see PanelFrame.h.
#include "widgets/PanelFrame.h"
#include "Theme.h"

#include <QEvent>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QPainter>
#include <QToolTip>
#include <QVBoxLayout>

namespace arena::monitor {

PanelFrame::PanelFrame(const QString& title, QWidget* content, const QString& description, QWidget* parent)
    : QFrame(parent), title_(title), description_(description), content_(content) {
    setFrameShape(QFrame::NoFrame);
    setAttribute(Qt::WA_StyledBackground, false);
    setAutoFillBackground(false);
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(8, theme::panelTitleHeight, 8, 8);
    lay->setSpacing(0);
    if (content_) {
        content_->setParent(this);
        lay->addWidget(content_);
    }
}

void PanelFrame::setTitle(const QString& title) {
    title_ = title;
    update();
}

QRect PanelFrame::infoRect() const {
    const QFontMetrics fm(theme::font(13, QFont::Medium));
    const int available = width() - 16 - 20;
    const int tw = qMin(fm.horizontalAdvance(title_), qMax(0, available));
    int x = 8 + tw + 8;
    if (centered_) x = (width() - tw) / 2 + tw + 8;
    return QRect(x, (theme::panelTitleHeight - 12) / 2, 12, 12);
}

void PanelFrame::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Background + 1 px border (radius 2).
    QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(QPen(theme::panelBorder, 1));
    p.setBrush(theme::panelBg);
    p.drawRoundedRect(r, theme::panelRadius, theme::panelRadius);

    // Title (elided when the panel is narrow) + info glyph.
    const QFont tf = theme::font(13, QFont::Medium);
    p.setFont(tf);
    const QFontMetrics fm(tf);
    const int available = width() - 16 - 20;     // room for the glyph
    const QString txt = fm.elidedText(title_, Qt::ElideRight, qMax(10, available));
    const int tw = fm.horizontalAdvance(txt);
    int x = 8;
    if (centered_) x = (width() - tw) / 2;
    p.setPen(theme::text);
    p.drawText(QRect(x, 0, tw + 4, theme::panelTitleHeight), Qt::AlignLeft | Qt::AlignVCenter, txt);

    if (!description_.isEmpty()) {
        const QRect ir = infoRect();
        p.setPen(QPen(theme::textMuted, 1.1));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QRectF(ir).adjusted(0.5, 0.5, -0.5, -0.5));
        p.setFont(theme::font(9, QFont::Bold));
        p.drawText(ir, Qt::AlignCenter, "i");
    }
}

bool PanelFrame::event(QEvent* e) {
    if (e->type() == QEvent::ToolTip) {
        auto* he = static_cast<QHelpEvent*>(e);
        if (!description_.isEmpty() && infoRect().adjusted(-4, -4, 4, 4).contains(he->pos())) {
            QToolTip::showText(he->globalPos(), description_, this);
        } else {
            QToolTip::hideText();
            e->ignore();
        }
        return true;
    }
    return QFrame::event(e);
}

} // namespace arena::monitor
