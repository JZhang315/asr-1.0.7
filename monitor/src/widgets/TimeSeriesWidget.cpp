// TimeSeriesWidget.cpp - see TimeSeriesWidget.h.
#include "widgets/TimeSeriesWidget.h"
#include "Theme.h"

#include <QDateTime>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace arena::monitor {

namespace {

constexpr int kLegendMaxHeight = 60;
constexpr int kLegendLineHeight = 18;

bool finite(double v) { return !std::isnan(v) && !std::isinf(v); }

// Nice tick step: 1/2/2.5/5 x 10^k (decimal) or the same within a 1024 base (bytes).
double niceStep(double raw, bool binary) {
    if (!(raw > 0) || !finite(raw)) return 1.0;
    double base = 1.0;
    if (binary) { while (raw >= 1024.0 * base) base *= 1024.0; }
    const double r = raw / base;
    const double mag = std::pow(10.0, std::floor(std::log10(r)));
    const double n = r / mag;
    double nice = n <= 1.0 ? 1.0 : n <= 2.0 ? 2.0 : n <= 2.5 ? 2.5 : n <= 5.0 ? 5.0 : 10.0;
    double step = nice * mag;
    if (binary && step > 512.0) step = 1024.0;
    return step * base;
}

double niceTimeStep(double rangeSec, double plotWidth) {
    static const double steps[] = {1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600, 7200,
                                   10800, 21600, 43200, 86400, 172800, 604800};
    const int target = std::max(2, int(plotWidth / 75.0));
    const double raw = rangeSec / target;
    for (double s : steps) if (s >= raw) return s;
    return 604800.0 * std::ceil(raw / 604800.0);
}

} // namespace

// ---------------------------------------------------------------------------
// Legend
// ---------------------------------------------------------------------------
class TimeSeriesWidget::Legend : public QWidget {
public:
    explicit Legend(QWidget* parent = nullptr) : QWidget(parent) {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setAttribute(Qt::WA_TranslucentBackground);
    }
    struct Item { QString name; QColor color; int width = 0; };

    void setItems(const QVector<Series>& series) {
        items_.clear();
        const QFontMetrics fm(theme::font(12));
        for (const Series& s : series) items_.push_back({s.name, s.color, 14 + 6 + fm.horizontalAdvance(s.name)});
        relayout();
    }
    int contentHeight() const { return lines_ * kLegendLineHeight; }
    std::function<void()> onHeightChanged;

protected:
    void resizeEvent(QResizeEvent*) override { relayout(); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setFont(theme::font(12));
        int x = 0, y = 0;
        const int w = std::max(1, width());
        for (const Item& it : items_) {
            if (x > 0 && x + it.width > w) { x = 0; y += kLegendLineHeight; }
            p.fillRect(QRect(x, y + kLegendLineHeight / 2 - 1, 14, 3), it.color);
            p.setPen(theme::text);
            p.drawText(QRect(x + 20, y, it.width - 20 + 4, kLegendLineHeight), Qt::AlignLeft | Qt::AlignVCenter, it.name);
            x += it.width + 16;
        }
    }

private:
    void relayout() {
        int x = 0, lines = items_.isEmpty() ? 0 : 1;
        const int w = std::max(1, width());
        for (const Item& it : items_) {
            if (x > 0 && x + it.width > w) { x = 0; ++lines; }
            x += it.width + 16;
        }
        if (lines != lines_) {
            lines_ = lines;
            setMinimumHeight(contentHeight());
            setMaximumHeight(contentHeight());
            if (onHeightChanged) onHeightChanged();
        }
        update();
    }
    QVector<Item> items_;
    int lines_ = 0;
};

// ---------------------------------------------------------------------------
// Plot
// ---------------------------------------------------------------------------
class TimeSeriesWidget::Plot : public QWidget {
public:
    explicit Plot(const Options& o, QWidget* parent = nullptr) : QWidget(parent), opt_(o) {
        setMouseTracking(true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMinimumHeight(40);
    }

    Options opt_;
    QVector<double> t_;
    QVector<Series> series_;
    double xMin_ = std::nan(""), xMax_ = std::nan("");
    int hover_ = -1;
    int axisWidth_ = 48;

    bool hasData() const {
        if (t_.isEmpty()) return false;
        for (const Series& s : series_)
            for (double v : s.values) if (finite(v)) return true;
        return false;
    }

    void computeRange(double plotHeight, double& yMin, double& yMax, double& step) const {
        double dmin = std::numeric_limits<double>::infinity();
        double dmax = -std::numeric_limits<double>::infinity();
        const int n = t_.size();
        if (opt_.stacked) {
            QVector<double> pos(n, 0.0), neg(n, 0.0);
            for (const Series& s : series_) {
                if (!s.stacked) {
                    for (double v : s.values) if (finite(v)) { dmin = std::min(dmin, v); dmax = std::max(dmax, v); }
                    continue;
                }
                for (int i = 0; i < n && i < s.values.size(); ++i) {
                    const double v = s.values[i];
                    if (!finite(v)) continue;
                    if (v >= 0) pos[i] += v; else neg[i] += v;
                }
            }
            for (int i = 0; i < n; ++i) { dmax = std::max(dmax, pos[i]); dmin = std::min(dmin, neg[i]); }
        } else {
            for (const Series& s : series_)
                for (double v : s.values) if (finite(v)) { dmin = std::min(dmin, v); dmax = std::max(dmax, v); }
        }
        if (!finite(dmin) || !finite(dmax)) { dmin = 0; dmax = 1; }
        if (opt_.softZero) { dmin = std::min(dmin, 0.0); dmax = std::max(dmax, 0.0); }
        if (finite(opt_.fixedMin)) dmin = opt_.fixedMin;
        if (finite(opt_.fixedMax)) dmax = opt_.fixedMax;
        if (dmax <= dmin) dmax = dmin + 1.0;
        const int target = std::max(2, int(plotHeight / 32.0));
        step = niceStep((dmax - dmin) / target, units::isBinary(opt_.unit));
        yMin = finite(opt_.fixedMin) ? opt_.fixedMin : std::floor(dmin / step + 1e-9) * step;
        yMax = finite(opt_.fixedMax) ? opt_.fixedMax : std::ceil(dmax / step - 1e-9) * step;
        if (yMax <= yMin) yMax = yMin + step;
    }

    QRectF plotRect() const {
        return QRectF(axisWidth_, 8, width() - axisWidth_ - 10, height() - 8 - 22);
    }

    int indexAt(double px) const {
        if (t_.isEmpty()) return -1;
        const QRectF pr = plotRect();
        const double x0 = finite(xMin_) ? xMin_ : t_.first();
        const double x1 = finite(xMax_) ? xMax_ : t_.last();
        if (x1 <= x0 || pr.width() <= 0) return -1;
        const double tt = x0 + (px - pr.left()) / pr.width() * (x1 - x0);
        int best = -1;
        double bestD = std::numeric_limits<double>::infinity();
        for (int i = 0; i < t_.size(); ++i) {
            const double d = std::fabs(t_[i] - tt);
            if (d < bestD) { bestD = d; best = i; }
        }
        return best;
    }

    QString tooltipHtml(int idx) const {
        const QDateTime dt = QDateTime::fromSecsSinceEpoch(qint64(t_[idx]));
        QString html = "<div style='font-size:12px'><b>" + dt.toString("yyyy-MM-dd HH:mm:ss") + "</b>"
                       "<table cellspacing='0' cellpadding='1'>";
        for (const Series& s : series_) {
            const double v = idx < s.values.size() ? s.values[idx] : std::nan("");
            html += "<tr><td><span style='color:" + s.color.name() + "'>&#9644;</span></td><td>" + s.name.toHtmlEscaped()
                    + "</td><td align='right'>&nbsp;&nbsp;" + units::format(s.unit, v) + "</td></tr>";
        }
        html += "</table></div>";
        return html;
    }

protected:
    void mouseMoveEvent(QMouseEvent* e) override {
        const int idx = plotRect().contains(e->pos()) ? indexAt(e->pos().x()) : -1;
        if (idx != hover_) {
            hover_ = idx;
            update();
        }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const QPoint gp = e->globalPosition().toPoint();
#else
        const QPoint gp = e->globalPos();
#endif
        if (hover_ >= 0 && !series_.isEmpty())
            QToolTip::showText(gp + QPoint(16, 8), tooltipHtml(hover_), this, rect());
        else
            QToolTip::hideText();
    }
    void leaveEvent(QEvent*) override {
        hover_ = -1;
        QToolTip::hideText();
        update();
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QFont af = theme::font(11);
        const QFontMetrics fm(af);

        if (!hasData()) {
            p.setFont(theme::font(14));
            p.setPen(theme::textMuted);
            p.drawText(rect(), Qt::AlignCenter, "No data");
            return;
        }

        // Y range and axis labels (axis width adapts to the widest label).
        double yMin, yMax, step;
        computeRange(std::max(20.0, height() - 30.0), yMin, yMax, step);
        QVector<double> yTicks;
        QVector<QString> yLabels;
        int labelW = 0;
        for (double v = yMin; v <= yMax + step * 1e-6; v += step) {
            const double tv = std::fabs(v) < step * 1e-9 ? 0.0 : v;
            yTicks.push_back(tv);
            yLabels.push_back(units::formatAxis(opt_.unit, tv));
            labelW = std::max(labelW, fm.horizontalAdvance(yLabels.last()));
            if (yTicks.size() > 50) break;
        }
        axisWidth_ = labelW + 10;
        const QRectF pr = plotRect();
        if (pr.width() < 10 || pr.height() < 10) return;

        const double x0 = finite(xMin_) ? xMin_ : t_.first();
        const double x1 = finite(xMax_) ? xMax_ : t_.last();
        const double xr = std::max(1.0, x1 - x0);
        auto X = [&](double t) { return pr.left() + (t - x0) / xr * pr.width(); };
        auto Y = [&](double v) { return pr.bottom() - (v - yMin) / (yMax - yMin) * pr.height(); };

        // Grid + y labels
        p.setFont(af);
        for (int i = 0; i < yTicks.size(); ++i) {
            const double y = std::round(Y(yTicks[i])) + 0.5;
            p.setPen(QPen(theme::gridLine, 1));
            p.drawLine(QPointF(pr.left(), y), QPointF(pr.right(), y));
            p.setPen(theme::axis);
            p.drawText(QRectF(0, y - 8, axisWidth_ - 6, 16), Qt::AlignRight | Qt::AlignVCenter, yLabels[i]);
        }
        // X ticks aligned to local time
        const double ts = niceTimeStep(xr, pr.width());
        const int off = QDateTime::currentDateTime().offsetFromUtc();
        const bool dateLabels = ts >= 86400.0;
        for (double tt = std::ceil((x0 + off) / ts) * ts - off; tt <= x1; tt += ts) {
            const double x = std::round(X(tt)) + 0.5;
            p.setPen(QPen(theme::gridLine, 1));
            p.drawLine(QPointF(x, pr.top()), QPointF(x, pr.bottom()));
            const QDateTime dt = QDateTime::fromSecsSinceEpoch(qint64(tt));
            const QString lbl = dateLabels ? dt.toString("MM/dd") : dt.toString("HH:mm");
            p.setPen(theme::axis);
            p.drawText(QRectF(x - 40, pr.bottom() + 4, 80, 16), Qt::AlignHCenter | Qt::AlignTop, lbl);
        }

        // Series
        p.save();
        p.setClipRect(pr.adjusted(-1, -1, 1, 1));
        const int n = t_.size();
        QVector<double> base(n, 0.0);
        QVector<double> baseNeg(n, 0.0);
        for (const Series& s : series_) {
            const bool stack = opt_.stacked && s.stacked;
            const double alpha = stack ? theme::stackedFillAlpha : theme::lineFillAlpha;
            int i = 0;
            while (i < n) {
                while (i < n && (i >= s.values.size() || !finite(s.values[i]))) ++i;
                const int start = i;
                while (i < n && i < s.values.size() && finite(s.values[i])) ++i;
                const int end = i;
                if (end <= start) continue;
                QPolygonF top, bottom;
                top.reserve(end - start);
                for (int k = start; k < end; ++k) {
                    const double v = s.values[k];
                    double b = 0.0;
                    if (stack) b = v >= 0 ? base[k] : baseNeg[k];
                    top << QPointF(X(t_[k]), Y(b + v));
                    if (s.fill) bottom << QPointF(X(t_[k]), Y(b));
                }
                if (s.fill) {
                    QPolygonF poly = top;
                    for (int k = bottom.size() - 1; k >= 0; --k) poly << bottom[k];
                    QPainterPath path;
                    path.addPolygon(poly);
                    path.closeSubpath();
                    p.fillPath(path, theme::withAlpha(s.color, alpha));
                }
                p.setPen(QPen(s.color, 1.2, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
                if (top.size() == 1) p.drawLine(top[0] + QPointF(-1.5, 0), top[0] + QPointF(1.5, 0));
                else p.drawPolyline(top);
                if (stack) for (int k = start; k < end; ++k) {
                    const double v = s.values[k];
                    if (v >= 0) base[k] += v; else baseNeg[k] += v;
                }
            }
        }

        // Crosshair + markers
        if (hover_ >= 0 && hover_ < n) {
            const double x = X(t_[hover_]);
            p.setPen(QPen(theme::crosshair, 1));
            p.drawLine(QPointF(x, pr.top()), QPointF(x, pr.bottom()));
            QVector<double> b(series_.size(), 0.0);
            double accPos = 0.0, accNeg = 0.0;
            for (const Series& s : series_) {
                const double v = hover_ < s.values.size() ? s.values[hover_] : std::nan("");
                if (!finite(v)) continue;
                double y;
                if (opt_.stacked && s.stacked) {
                    if (v >= 0) { accPos += v; y = accPos; } else { accNeg += v; y = accNeg; }
                } else {
                    y = v;
                }
                p.setPen(QPen(theme::panelBg, 1));
                p.setBrush(s.color);
                p.drawEllipse(QPointF(x, Y(y)), 3.5, 3.5);
            }
        }
        p.restore();
    }
};

// ---------------------------------------------------------------------------
// TimeSeriesWidget
// ---------------------------------------------------------------------------
TimeSeriesWidget::TimeSeriesWidget(const Options& options, QWidget* parent) : QWidget(parent) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(2);
    plot_ = new Plot(options, this);
    legend_ = new Legend();
    legendArea_ = new QScrollArea(this);
    legendArea_->setWidgetResizable(true);
    legendArea_->setFrameShape(QFrame::NoFrame);
    legendArea_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    legendArea_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    legendArea_->setWidget(legend_);
    legendArea_->setFixedHeight(0);
    legendArea_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    legend_->onHeightChanged = [this]() {
        legendArea_->setFixedHeight(std::min(kLegendMaxHeight, legend_->contentHeight()));
    };
    lay->addWidget(plot_, 1);
    lay->addWidget(legendArea_, 0);
}

void TimeSeriesWidget::setOptions(const Options& options) {
    plot_->opt_ = options;
    plot_->update();
}

void TimeSeriesWidget::setData(const QVector<double>& t, const QVector<Series>& series, double xMin, double xMax) {
    plot_->t_ = t;
    plot_->series_ = series;
    plot_->xMin_ = xMin;
    plot_->xMax_ = xMax;
    if (plot_->hover_ >= t.size()) plot_->hover_ = -1;
    legend_->setItems(series);
    plot_->update();
}

void TimeSeriesWidget::clear() {
    setData({}, {});
}

int TimeSeriesWidget::plotWidth() const {
    return std::max(50, plot_->width() - plot_->axisWidth_ - 10);
}

} // namespace arena::monitor
