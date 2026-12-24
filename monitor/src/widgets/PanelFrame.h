// PanelFrame.h - a Grafana style panel: 1 px border, title row with an info
// glyph (tooltip = description) and one content widget below.
#pragma once

#include <QFrame>
#include <QString>

namespace arena::monitor {

class PanelFrame : public QFrame {
    Q_OBJECT
public:
    explicit PanelFrame(const QString& title, QWidget* content, const QString& description = QString(),
                        QWidget* parent = nullptr);

    void setTitle(const QString& title);
    QString title() const { return title_; }
    void setDescription(const QString& description) { description_ = description; }
    QWidget* content() const { return content_; }
    void setTitleCentered(bool centered) { centered_ = centered; update(); }

protected:
    void paintEvent(QPaintEvent*) override;
    bool event(QEvent* e) override;

private:
    QRect infoRect() const;
    QString title_;
    QString description_;
    QWidget* content_ = nullptr;
    bool centered_ = false;
    int titleTextWidth_ = 0;
};

} // namespace arena::monitor
