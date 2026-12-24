// PressureWidget.cpp - see PressureWidget.h.
#include "widgets/PressureWidget.h"
#include "Theme.h"
#include "Units.h"

#include <QFontMetrics>
#include <QPainter>

#include <algorithm>

namespace arena::monitor {

PressureWidget::PressureWidget(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void PressureWidget::setValues(double cpu, double mem, double io) {
    values_ = {cpu, mem, io};
    update();
}

void PressureWidget::paintEvent(QPaintEvent*) {
    static const char* names[3] = {"CPU", "Mem", "I/O"};
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QFont lf = theme::font(12);
    const QFontMetrics fm(lf);
    const int labelW = fm.horizontalAdvance("Mem") + 8;
    const int valueW = fm.horizontalAdvance("100.0%") + 4;
    const int rows = 3;
    const int rowH = height() / rows;
    const int barH = std::clamp(int(rowH * 0.55), 8, 18);
    const int barX = labelW;
    const int barW = std::max(10, width() - labelW - valueW - 6);

    for (int i = 0; i < rows; ++i) {
        const int cy = i * rowH + rowH / 2;
        p.setFont(lf);
        p.setPen(theme::text);
        p.drawText(QRect(0, cy - rowH / 2, labelW, rowH), Qt::AlignLeft | Qt::AlignVCenter, names[i]);

        const QRectF bar(barX, cy - barH / 2.0, barW, barH);
        p.setPen(Qt::NoPen);
        p.setBrush(theme::gaugeTrack);
        p.drawRect(bar);

        const double v = values_[i];
        QString txt;
        QColor col = theme::textMuted;
        if (!units::isNull(v)) {
            col = theme::thresholdColor(v, warn_, crit_);
            const double f = std::clamp(v / 100.0, 0.0, 1.0);
            const double w = std::max(2.0, bar.width() * f);
            p.setBrush(theme::withAlpha(col, 0.35));
            p.drawRect(QRectF(bar.left(), bar.top(), w, bar.height()));
            p.setBrush(col);
            p.drawRect(QRectF(bar.left() + w - 2, bar.top(), 2, bar.height()));
            txt = units::percent(v, 1);
        } else {
            txt = "N/A";
        }
        p.setPen(col);
        p.drawText(QRect(barX + barW + 6, cy - rowH / 2, valueW, rowH), Qt::AlignLeft | Qt::AlignVCenter, txt);
    }
}

} // namespace arena::monitor
