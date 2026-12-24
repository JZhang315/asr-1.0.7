// TableWidget.h - read-only dark table for the cluster row (gateways, battle
// nodes, rooms, session registry).
#pragma once

#include <QStringList>
#include <QTableWidget>
#include <QVector>

namespace arena::monitor {

class TableWidget : public QTableWidget {
    Q_OBJECT
public:
    explicit TableWidget(const QStringList& columns, QWidget* parent = nullptr);
    void setRows(const QVector<QStringList>& rows);
    void setEmptyText(const QString& text) { emptyText_ = text; viewport()->update(); }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QString emptyText_ = "No data";
};

} // namespace arena::monitor
