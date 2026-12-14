// GaugeWidget.cpp - see GaugeWidget.h.
#include "widgets/GaugeWidget.h"
#include "Theme.h"
#include "Units.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QPen>

#include <algorithm>

namespace arena::monitor {

namespace {
constexpr double kStartDeg = 210.0;   // Qt convention: 0° = 3 o'clock, counter-clockwise positive
constexpr double kSweepDeg = 240.0;   // clockwise sweep to -30°
} // namespace

GaugeWidget::GaugeWidget(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void GaugeWidget::setRange(double min, double max) {
    min_ = min;
    max_ = max > min ? max : min + 1;
    update();
}

void GaugeWidget::setThresholds(double warn, double crit) {
    warn_ = warn;
    crit_ = crit;
    update();
}

void GaugeWidget::setValue(double value) {
    value_ = value;
    update();
}

void GaugeWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF area = QRectF(rect()).adjusted(2, 2, -2, -2);
    if (area.width() < 20 || area.height() < 20) return;

    // The arc's bounding box spans 2R horizontally and 1.5R vertically
    // (top of the circle to the arc ends at sin(30°) = 0.5R below the centre).
    const double R = std::max(10.0, std::min(area.width() / 2.0, area.height() / 1.5) - 2.0);
    const double outerW = std::max(2.0, R * 0.05);
    const double gap = std::max(2.0, R * 0.05);
    const double innerW = std::max(6.0, R * 0.20);
    const QPointF c(area.center().x(), area.top() + (area.height() - 1.5 * R) / 2.0 + R);

    const bool isNull = units::isNull(value_);
    const double span = max_ - min_;
    auto frac = [&](double v) { return std::clamp((v - min_) / span, 0.0, 1.0); };
    auto arc = [&](double radius, double width, double f0, double f1, const QColor& col) {
        if (f1 <= f0) return;
        QPen pen(col, width, Qt::SolidLine, Qt::FlatCap);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        const QRectF box(c.x() - radius, c.y() - radius, 2 * radius, 2 * radius);
        const int start = int(std::lround((kStartDeg - kSweepDeg * f0) * 16.0));
        const int sweep = -int(std::lround(kSweepDeg * (f1 - f0) * 16.0));
        p.drawArc(box, start, sweep);
    };

    // Thin outer threshold arc: green, orange, red segments.
    const double rOuter = R - outerW / 2.0;
    arc(rOuter, outerW, 0.0, frac(warn_), theme::green);
    arc(rOuter, outerW, frac(warn_), frac(crit_), theme::orange);
    arc(rOuter, outerW, frac(crit_), 1.0, theme::red);

    // Thick value arc on the track.
    const double rInner = R - outerW - gap - innerW / 2.0;
    arc(rInner, innerW, 0.0, 1.0, theme::gaugeTrack);
    const QColor valueColor = isNull ? theme::green : theme::thresholdColor(value_, warn_, crit_);
    if (!isNull) arc(rInner, innerW, 0.0, frac(value_), valueColor);

    // Value text (bold, same color as the arc) in the lower half of the free
    // inner circle; the font shrinks until the text fits the chord at its bottom edge.
    const QString txt = isNull ? QStringLiteral("N/A") : (fmt_ ? fmt_(value_) : units::percent(value_));
    const double rFree = rInner - innerW / 2.0 - 2.0;
    const double textCy = 0.28 * R;
    int px = int(std::clamp(R * 0.38, 12.0, 80.0));
    QFont vf = theme::font(px, QFont::Bold);
    for (; px > 9; --px) {
        vf.setPixelSize(px);
        const QFontMetricsF fm(vf);
        const double w = fm.horizontalAdvance(txt);
        const double bottom = textCy + fm.capHeight() * 0.5;
        const double chord = bottom < rFree ? 2.0 * std::sqrt(rFree * rFree - bottom * bottom) : 2.0 * rFree;
        if (w <= chord - 4.0) break;
    }
    p.setFont(vf);
    p.setPen(valueColor);
    const QRectF tr(c.x() - R, c.y() + textCy - px, 2 * R, 2.0 * px);
    p.drawText(tr, Qt::AlignCenter, txt);
}

} // namespace arena::monitor
