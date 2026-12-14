// TopBar.h - dashboard header: title, node selector (+ "Add node…"), time
// range picker, zoom-out, refresh button and refresh interval.
#pragma once

#include <QStringList>
#include <QWidget>

class QComboBox;
class QToolButton;

namespace arena::monitor {

class TopBar : public QWidget {
    Q_OBJECT
public:
    explicit TopBar(QWidget* parent = nullptr);

    // Node entries: display text + source string ("http://..." or "file:...").
    void setNodes(const QStringList& labels, const QStringList& sources, int current);
    QString currentSource() const;
    int rangeSec() const;
    void setRangeSec(int sec);
    int refreshSec() const;
    void setRefreshSec(int sec);
    bool zoomOut();                                  // next larger range; false when already at max

    static const QVector<int>& rangeOptions();
    static const QVector<int>& refreshOptions();

signals:
    void nodeChanged(const QString& source);
    void addNodeRequested();
    void rangeChanged(int sec);
    void refreshIntervalChanged(int sec);
    void refreshRequested();

private:
    QComboBox* node_ = nullptr;
    QComboBox* range_ = nullptr;
    QComboBox* refresh_ = nullptr;
    QToolButton* zoomOut_ = nullptr;
    QToolButton* refreshBtn_ = nullptr;
    int lastNodeIndex_ = 0;
};

} // namespace arena::monitor
