// main.cpp - arena_monitor entry point: command line, dark Fusion palette and
// stylesheet, main window.
//   arena_monitor [--url http://host:port]... [--fixture file.json] [--range sec]
//                 [--refresh sec] [--expand-all] [--screenshot out.png] [--width n] [--height n]
#include "MainWindow.h"
#include "Theme.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QPalette>
#include <QStyleFactory>

#include <cstdio>

namespace {

void applyDarkTheme(QApplication& app) {
    app.setStyle(QStyleFactory::create("Fusion"));
    using namespace arena::monitor;
    QPalette p;
    p.setColor(QPalette::Window, theme::pageBg);
    p.setColor(QPalette::WindowText, theme::text);
    p.setColor(QPalette::Base, theme::panelBg);
    p.setColor(QPalette::AlternateBase, QColor(0x1c, 0x1f, 0x24));
    p.setColor(QPalette::ToolTipBase, theme::tooltipBg);
    p.setColor(QPalette::ToolTipText, theme::text);
    p.setColor(QPalette::Text, theme::text);
    p.setColor(QPalette::Button, theme::panelBg);
    p.setColor(QPalette::ButtonText, theme::text);
    p.setColor(QPalette::BrightText, Qt::white);
    p.setColor(QPalette::Highlight, theme::accent);
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, theme::accent);
    p.setColor(QPalette::PlaceholderText, theme::textMuted);
    p.setColor(QPalette::Disabled, QPalette::Text, theme::textMuted);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, theme::textMuted);
    p.setColor(QPalette::Disabled, QPalette::WindowText, theme::textMuted);
    app.setPalette(p);
    app.setFont(theme::font(13));
    app.setStyleSheet(theme::styleSheet());
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName("Arena");
    QApplication::setApplicationName("Monitor");
    QApplication::setApplicationVersion(ARENA_MONITOR_VERSION);

    QCommandLineParser parser;
    parser.setApplicationDescription("Grafana style desktop dashboard for Arena server nodes (reads /api/metrics).");
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption urlOpt({"u", "url"}, "Node dashboard URL (repeatable; the first one is selected).", "http://host:port");
    QCommandLineOption fixtureOpt("fixture", "Load this /api/metrics JSON file instead of polling a node.", "file");
    QCommandLineOption rangeOpt("range", "Initial time range in seconds (default 3600).", "sec", "3600");
    QCommandLineOption refreshOpt("refresh", "Auto refresh interval in seconds, 0 = off (default 10).", "sec", "10");
    QCommandLineOption expandOpt("expand-all", "Open every dashboard row.");
    QCommandLineOption shotOpt("screenshot", "Render the window once data arrived, save it as PNG and exit.", "png");
    QCommandLineOption widthOpt("width", "Window width (default 1500).", "px", "1500");
    QCommandLineOption heightOpt("height", "Window height (default 1300).", "px", "1300");
    parser.addOptions({urlOpt, fixtureOpt, rangeOpt, refreshOpt, expandOpt, shotOpt, widthOpt, heightOpt});
    parser.process(app);

    arena::monitor::Options o;
    o.urls = parser.values(urlOpt);
    o.fixture = parser.value(fixtureOpt);
    o.rangeSec = qMax(10, parser.value(rangeOpt).toInt());
    o.refreshSec = qMax(0, parser.value(refreshOpt).toInt());
    o.expandAll = parser.isSet(expandOpt);
    o.screenshot = parser.value(shotOpt);
    o.width = qMax(400, parser.value(widthOpt).toInt());
    o.height = qMax(300, parser.value(heightOpt).toInt());

    applyDarkTheme(app);
    arena::monitor::MainWindow w(o);
    w.show();
    return app.exec();
}
