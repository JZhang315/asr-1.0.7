// RowHeader.h - collapsible dashboard row header: chevron, bold title and the
// italic "(n panels)" count. Clicking toggles the row body.
#pragma once

#include <QWidget>

namespace arena::monitor {

class RowHeader : public QWidget {
    Q_OBJECT
public:
    explicit RowHeader(const QString& title, int panelCount, bool open, QWidget* parent = nullptr);

    bool isOpen() const { return open_; }
    void setOpen(bool open);
    void setPanelCount(int n);
    QString title() const { return title_; }

signals:
    void toggled(bool open);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    void enterEvent(QEnterEvent*) override;
#else
    void enterEvent(QEvent*) override;
#endif
    void leaveEvent(QEvent*) override;

private:
    QString title_;
    int count_ = 0;
    bool open_ = false;
    bool hover_ = false;
};

} // namespace arena::monitor
