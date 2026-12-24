// GaugeWidget.h - Grafana style gauge: 240° arc (-210° to +30°), thick value
// arc colored by threshold, thin outer threshold arc, big colored number.
#pragma once

#include <QWidget>

#include <cmath>
#include <functional>

namespace arena::monitor {

class GaugeWidget : public QWidget {
    Q_OBJECT
public:
    using Formatter = std::function<QString(double)>;

    explicit GaugeWidget(QWidget* parent = nullptr);

    void setRange(double min, double max);
    void setThresholds(double warn, double crit);
    void setValue(double value);                    // NaN = "N/A"
    void setFormatter(Formatter f) { fmt_ = std::move(f); update(); }
    double value() const { return value_; }

    QSize minimumSizeHint() const override { return {60, 50}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    double min_ = 0, max_ = 100;
    double warn_ = 80, crit_ = 90;
    double value_ = std::nan("");
    Formatter fmt_;
};

} // namespace arena::monitor
