// TimeSeriesWidget.h - QPainter time series chart: stacked areas or lines
// with fill, nulls as gaps, unit aware axes, grid, crosshair + tooltip and a
// wrapping legend below that scrolls when taller than 60 px.
#pragma once

#include "Units.h"

#include <QColor>
#include <QString>
#include <QVector>
#include <QWidget>

#include <cmath>

class QScrollArea;

namespace arena::monitor {

struct Series {
    QString name;
    QColor color;
    QVector<double> values;                 // same length as t; NaN = gap
    units::Unit unit = units::Unit::Short;  // tooltip unit (axis uses the panel unit)
    bool stacked = true;                    // part of the stack when the panel is stacked
    bool fill = true;                       // area fill below the line
};

class TimeSeriesWidget : public QWidget {
    Q_OBJECT
public:
    struct Options {
        units::Unit unit = units::Unit::Short;
        bool stacked = false;
        double fixedMin = std::nan("");
        double fixedMax = std::nan("");
        bool softZero = true;               // auto range always includes 0
    };

    explicit TimeSeriesWidget(const Options& options, QWidget* parent = nullptr);

    void setOptions(const Options& options);
    // xMin/xMax = visible time window (epoch seconds); NaN = derive from t.
    void setData(const QVector<double>& t, const QVector<Series>& series,
                 double xMin = std::nan(""), double xMax = std::nan(""));
    void clear();

    // Current width of the plotting area in pixels (used to pick "points").
    int plotWidth() const;

private:
    class Plot;
    class Legend;
    Plot* plot_ = nullptr;
    QScrollArea* legendArea_ = nullptr;
    Legend* legend_ = nullptr;
};

} // namespace arena::monitor
