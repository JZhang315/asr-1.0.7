// StatWidget.h - a single big value (stat tile), e.g. "CPU Cores  4".
#pragma once

#include <QWidget>

namespace arena::monitor {

class StatWidget : public QWidget {
    Q_OBJECT
public:
    explicit StatWidget(QWidget* parent = nullptr);
    void setText(const QString& text);
    void setColor(const QColor& color);
    QSize minimumSizeHint() const override { return {40, 24}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QString text_ = "N/A";
    QColor color_;
};

} // namespace arena::monitor
