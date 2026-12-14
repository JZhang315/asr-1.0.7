// TableWidget.cpp - see TableWidget.h.
#include "widgets/TableWidget.h"
#include "Theme.h"

#include <QHeaderView>
#include <QPainter>

namespace arena::monitor {

TableWidget::TableWidget(const QStringList& columns, QWidget* parent) : QTableWidget(parent) {
    setColumnCount(columns.size());
    setHorizontalHeaderLabels(columns);
    verticalHeader()->setVisible(false);
    verticalHeader()->setDefaultSectionSize(22);
    horizontalHeader()->setStretchLastSection(true);
    horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    horizontalHeader()->setHighlightSections(false);
    horizontalHeader()->setFont(theme::font(12, QFont::DemiBold));
    setFont(theme::font(12));
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setSelectionMode(QAbstractItemView::NoSelection);
    setFocusPolicy(Qt::NoFocus);
    setAlternatingRowColors(true);
    setShowGrid(false);
    setWordWrap(false);
    setFrameShape(QFrame::NoFrame);
}

void TableWidget::setRows(const QVector<QStringList>& rows) {
    setUpdatesEnabled(false);
    setRowCount(rows.size());
    for (int r = 0; r < rows.size(); ++r) {
        const QStringList& cells = rows[r];
        for (int c = 0; c < columnCount(); ++c) {
            const QString text = c < cells.size() ? cells[c] : QString();
            QTableWidgetItem* item = this->item(r, c);
            if (!item) {
                item = new QTableWidgetItem();
                setItem(r, c, item);
            }
            item->setText(text);
            bool numeric = false;
            text.toDouble(&numeric);
            item->setTextAlignment((numeric ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
        }
    }
    setUpdatesEnabled(true);
}

void TableWidget::paintEvent(QPaintEvent* e) {
    QTableWidget::paintEvent(e);
    if (rowCount() == 0) {
        QPainter p(viewport());
        p.setFont(theme::font(13));
        p.setPen(theme::textMuted);
        p.drawText(viewport()->rect(), Qt::AlignCenter, emptyText_);
    }
}

} // namespace arena::monitor
