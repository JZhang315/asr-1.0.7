// PressureWidget.h - three horizontal bars (CPU / Mem / I/O) for the PSI
// "some avg10" pressure values, colored by threshold, "N/A" when unavailable.
#pragma once

#include <QWidget>

#include <array>
#include <cmath>

namespace arena::monitor {

class PressureWidget : public QWidget {
    Q_OBJECT
public:
    explicit PressureWidget(QWidget* parent = nullptr);
    void setValues(double cpu, double mem, double io);   // percent, NaN = N/A
    void setThresholds(double warn, double crit) { warn_ = warn; crit_ = crit; update(); }
    QSize minimumSizeHint() const override { return {80, 60}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    std::array<double, 3> values_{std::nan(""), std::nan(""), std::nan("")};
    double warn_ = 50, crit_ = 80;
};

} // namespace arena::monitor
