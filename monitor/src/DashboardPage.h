// DashboardPage.h - scrollable page with collapsible rows; each row lays its
// panels out on a 24 column grid (8 px gaps, pixel heights) built from
// PanelSpec.h and refreshed from MetricsData.
#pragma once

#include "MetricsClient.h"
#include "PanelSpec.h"

#include <QMap>
#include <QScrollArea>
#include <QVector>

#include <functional>

class QVBoxLayout;

namespace arena::monitor {

class RowHeader;
class TimeSeriesWidget;

class DashboardPage : public QScrollArea {
    Q_OBJECT
public:
    explicit DashboardPage(QWidget* parent = nullptr);

    void setExpandAll(bool expand);
    void setData(const MetricsData& data, int rangeSec);
    // Width in pixels of a half-width (w = 12) time series plot, for the "points" request.
    int plotWidthHint() const;

private:
    struct PanelInst {
        PanelSpec spec;
        QWidget* widget = nullptr;
        TimeSeriesWidget* chart = nullptr;
        std::function<void(const MetricsData&, int)> update;
    };
    struct RowInst {
        RowSpec spec;
        RowHeader* header = nullptr;
        QWidget* body = nullptr;
        QVector<PanelInst> panels;
    };

    void rebuild(const QString& role);
    PanelInst makePanel(const PanelSpec& spec);
    PanelInst makeStatBlock(const PanelSpec& spec);

    QWidget* content_ = nullptr;
    QVBoxLayout* layout_ = nullptr;
    QVector<RowInst> rows_;
    QMap<QString, bool> openState_;
    QString builtRole_ = "?";
    bool expandAll_ = false;
    MetricsData last_;
    int lastRange_ = 3600;
};

} // namespace arena::monitor
