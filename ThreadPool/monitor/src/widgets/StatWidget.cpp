// StatWidget.cpp - see StatWidget.h.
#include "widgets/StatWidget.h"
#include "Theme.h"

#include <QPainter>

#include <algorithm>

namespace arena::monitor {

StatWidget::StatWidget(QWidget* parent) : QWidget(parent), color_(theme::text) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void StatWidget::setText(const QString& text) {
    text_ = text.isEmpty() ? QStringLiteral("N/A") : text;
    update();
}

void StatWidget::setColor(const QColor& color) {
    color_ = color;
    update();
}

void StatWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    // 20 px in the small tiles of row 1, grows with the tile like Grafana's auto size.
    const int px = int(std::clamp(std::min(height() * 0.55, width() * 0.14), 20.0, 48.0));
    p.setFont(theme::font(px, QFont::Bold));
    p.setPen(color_);
    p.drawText(rect(), Qt::AlignCenter, text_);
}

} // namespace arena::monitor
