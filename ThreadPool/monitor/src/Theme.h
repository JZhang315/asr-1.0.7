// Theme.h - colors, fonts and the application stylesheet of arena_monitor.
// Everything here mirrors the "Palette and style" table of
// docs/monitoring-api.md so the Qt app and the embedded web page look alike.
#pragma once

#include <QColor>
#include <QFont>
#include <QString>
#include <QStringList>

namespace arena::monitor::theme {

// Page / panels
inline const QColor pageBg{0x11, 0x12, 0x17};
inline const QColor panelBg{0x18, 0x1b, 0x1f};
inline const QColor panelBorder{0x2c, 0x32, 0x35};
inline const QColor tooltipBg{0x22, 0x25, 0x2b};
inline const QColor hoverBg{0x1f, 0x23, 0x28};
inline constexpr int panelRadius = 2;
inline constexpr int panelGap = 8;
inline constexpr int panelTitleHeight = 28;

// Text
inline const QColor text{0xcc, 0xcc, 0xdc};
inline const QColor textMuted{0x8e, 0x8e, 0x8e};
inline const QColor axis{0x9f, 0xa7, 0xb3};
inline const QColor gridLine{204, 204, 220, 18};   // rgba(204,204,220,0.07)
inline const QColor crosshair{204, 204, 220, 110};
inline const QColor errorText{0xf2, 0x49, 0x5c};
inline const QColor accent{0x32, 0x74, 0xd9};

// Thresholds / gauge
inline const QColor green{0x73, 0xbf, 0x69};
inline const QColor orange{0xff, 0x98, 0x30};
inline const QColor red{0xf2, 0x49, 0x5c};
inline const QColor gaugeTrack{0x2b, 0x2f, 0x36};

// Series palette (by index)
inline const QStringList seriesPalette = {
    "#7EB26D", "#EAB839", "#6ED0E0", "#EF843C", "#E24D42", "#1F78C1", "#BA43A9",
    "#705DA0", "#508642", "#CCA300", "#447EBC", "#C15C17", "#890F02", "#0A437C",
    "#6D1F62", "#584477", "#B7DBAB", "#F4D598", "#70DBED", "#F9BA8F"};

inline QColor seriesColor(int index) {
    if (seriesPalette.isEmpty()) return green;
    return QColor(seriesPalette.at(((index % seriesPalette.size()) + seriesPalette.size()) % seriesPalette.size()));
}

inline QColor thresholdColor(double value, double warn, double crit) {
    if (value >= crit) return red;
    if (value >= warn) return orange;
    return green;
}

inline QColor withAlpha(QColor c, double alpha) {
    c.setAlphaF(alpha);
    return c;
}

inline constexpr double stackedFillAlpha = 0.25;
inline constexpr double lineFillAlpha = 0.10;

// Fonts: Inter, -apple-system, "Segoe UI", Roboto, Helvetica, Arial, sans-serif
inline QFont font(int pixelSize, int weight = QFont::Normal, bool italic = false) {
    QFont f;
    f.setFamilies({"Inter", "Segoe UI", "Roboto", "Helvetica", "Arial", "sans-serif"});
    f.setPixelSize(pixelSize);
    f.setWeight(static_cast<QFont::Weight>(weight));
    f.setItalic(italic);
    return f;
}

inline QString css(const QColor& c) { return c.name(QColor::HexRgb); }

// Application wide stylesheet (controls that are not custom painted).
inline QString styleSheet() {
    return QString(R"(
        QMainWindow, QDialog, QInputDialog { background: %1; }
        QWidget#page, QWidget#rowBody, QWidget#statBlock { background: %1; }
        QScrollArea { background: transparent; border: none; }
        QScrollArea > QWidget > QWidget { background: transparent; }
        QLabel { color: %3; background: transparent; }
        QComboBox {
            background: %2; color: %3; border: 1px solid %4; border-radius: 2px;
            padding: 2px 6px 2px 8px; min-height: 24px;
        }
        QComboBox:hover { border-color: #4b5156; }
        QComboBox::drop-down { border: none; width: 20px; }
        QComboBox::down-arrow { image: none; }
        QComboBox QAbstractItemView {
            background: %2; color: %3; border: 1px solid %4; outline: 0;
            selection-background-color: #2c3235; selection-color: %3;
        }
        QToolButton, QPushButton {
            background: %2; color: %3; border: 1px solid %4; border-radius: 2px;
            padding: 2px 8px; min-height: 24px;
        }
        QToolButton:hover, QPushButton:hover { background: #22262b; border-color: #4b5156; }
        QToolButton:pressed, QPushButton:pressed { background: #2c3235; }
        QLineEdit {
            background: %2; color: %3; border: 1px solid %4; border-radius: 2px; padding: 3px 6px;
            selection-background-color: %6;
        }
        QStatusBar { background: %1; color: %5; border-top: 1px solid %4; }
        QStatusBar::item { border: none; }
        QStatusBar QLabel { color: %5; padding: 0 6px; }
        QToolTip { background: #22252b; color: %3; border: 1px solid %4; padding: 4px; }
        QScrollBar:vertical { background: transparent; width: 8px; margin: 0; }
        QScrollBar::handle:vertical { background: #3a3f45; border-radius: 4px; min-height: 20px; }
        QScrollBar::handle:vertical:hover { background: #4b5156; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; background: none; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }
        QScrollBar:horizontal { background: transparent; height: 8px; margin: 0; }
        QScrollBar::handle:horizontal { background: #3a3f45; border-radius: 4px; min-width: 20px; }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; background: none; }
        QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: none; }
        QTableWidget {
            background: %2; alternate-background-color: #1c1f24; color: %3;
            border: none; gridline-color: %4; selection-background-color: #2c3235; selection-color: %3;
        }
        QTableWidget::item { padding: 2px 6px; border: none; }
        QHeaderView { background: %2; }
        QHeaderView::section {
            background: %2; color: %5; border: none; border-bottom: 1px solid %4;
            padding: 4px 6px; font-weight: 600;
        }
        QTableCornerButton::section { background: %2; border: none; }
        QMenu { background: %2; color: %3; border: 1px solid %4; }
        QMenu::item:selected { background: #2c3235; }
    )")
        .arg(css(pageBg), css(panelBg), css(text), css(panelBorder), css(textMuted), css(accent));
}

} // namespace arena::monitor::theme
