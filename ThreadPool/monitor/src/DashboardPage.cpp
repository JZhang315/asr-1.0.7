// DashboardPage.cpp - see DashboardPage.h.
#include "DashboardPage.h"
#include "Theme.h"
#include "Units.h"
#include "widgets/GaugeWidget.h"
#include "widgets/PanelFrame.h"
#include "widgets/PressureWidget.h"
#include "widgets/RowHeader.h"
#include "widgets/StatWidget.h"
#include "widgets/TableWidget.h"
#include "widgets/TimeSeriesWidget.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QResizeEvent>
#include <QScrollBar>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace arena::monitor {

namespace {

// Lays child widgets out on a `columns` wide grid with pixel heights and 8 px
// gaps; wraps to a new line when a cell does not fit. Height is fixed.
class GridBody : public QWidget {
public:
    explicit GridBody(int columns, QWidget* parent = nullptr) : QWidget(parent), columns_(columns) {
        setObjectName("rowBody");
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    void addCell(QWidget* w, int cols, int h) {
        w->setParent(this);
        cells_.push_back({w, std::clamp(cols, 1, columns_), h});
    }
    void finish() {
        int x = 0, lineH = 0, total = 0, lines = 0;
        for (const Cell& c : cells_) {
            if (x + c.cols > columns_ && x > 0) { total += lineH; ++lines; x = 0; lineH = 0; }
            x += c.cols;
            lineH = std::max(lineH, c.h);
        }
        if (x > 0) { total += lineH; ++lines; }
        if (lines > 1) total += (lines - 1) * theme::panelGap;
        setFixedHeight(total);
        relayout();
    }
protected:
    void resizeEvent(QResizeEvent*) override { relayout(); }
private:
    struct Cell { QWidget* w; int cols; int h; };
    void relayout() {
        const double gap = theme::panelGap;
        const double colW = (width() - (columns_ - 1) * gap) / double(columns_);
        int x = 0, lineH = 0;
        double y = 0;
        for (const Cell& c : cells_) {
            if (x + c.cols > columns_ && x > 0) { y += lineH + gap; x = 0; lineH = 0; }
            const int px0 = int(std::lround(x * (colW + gap)));
            const int px1 = int(std::lround((x + c.cols) * (colW + gap) - gap));
            c.w->setGeometry(px0, int(y), std::max(10, px1 - px0), c.h);
            x += c.cols;
            lineH = std::max(lineH, c.h);
        }
    }
    int columns_;
    QVector<Cell> cells_;
};

QString roomPhase(int phase) {
    switch (phase) { case 0: return "Waiting"; case 1: return "Running"; case 2: return "Finished"; default: return QString::number(phase); }
}
QString playerState(int s) {
    switch (s) { case 0: return "Offline"; case 1: return "Lobby"; case 2: return "Matching"; case 3: return "InRoom"; case 4: return "InBattle"; default: return QString::number(s); }
}
QString yesNo(const QJsonValue& v) { return v.toBool() ? "yes" : "no"; }
QString intStr(const QJsonValue& v) { return QString::number(qint64(v.toDouble())); }
// Counters the server reports as -1 when unknown (remote rooms).
QString countStr(const QJsonValue& v) { return v.toDouble() < 0 ? QString() : intStr(v); }

QVector<QStringList> tableRows(TableId id, const MetricsData& d) {
    QVector<QStringList> rows;
    switch (id) {
        case TableId::Gateways:
            for (const QJsonValue& v : d.nodes.value("gateways").toArray()) {
                const QJsonObject o = v.toObject();
                rows.push_back({o.value("nodeId").toString(), o.value("addr").toString(), intStr(o.value("sessions")),
                                units::duration(o.value("upSec").toDouble())});
            }
            break;
        case TableId::BattleNodes:
            for (const QJsonValue& v : d.nodes.value("battleNodes").toArray()) {
                const QJsonObject o = v.toObject();
                rows.push_back({o.value("nodeId").toString(), o.value("addr").toString(), yesNo(o.value("up")), intStr(o.value("rooms")),
                                intStr(o.value("clients")), intStr(o.value("queued")), units::shortCount(o.value("executed").toDouble()),
                                units::duration(o.value("upSec").toDouble())});
            }
            break;
        case TableId::Rooms: {
            int n = 0;
            for (const QJsonValue& v : d.rooms) {
                if (n++ >= 50) break;
                const QJsonObject o = v.toObject();
                QStringList names;
                for (const QJsonValue& nv : o.value("names").toArray()) names << nv.toString();
                const QString node = o.value("node").toString();
                rows.push_back({intStr(o.value("id")), intStr(o.value("size")), node.isEmpty() ? "(local)" : node,
                                roomPhase(o.value("phase").toInt()), units::duration(o.value("elapsedSec").toDouble()),
                                intStr(o.value("humans")), intStr(o.value("bots")), countStr(o.value("connected")), names.join(", ")});
            }
            break;
        }
        case TableId::Registry: {
            int n = 0;
            for (const QJsonValue& v : d.registry) {
                if (n++ >= 50) break;
                const QJsonObject o = v.toObject();
                const qint64 ms = qint64(o.value("updatedMs").toDouble());
                rows.push_back({intStr(o.value("accountId")), o.value("name").toString(), o.value("owner").toString(),
                                playerState(o.value("state").toInt()), intStr(o.value("roomId")), o.value("battleNode").toString(),
                                yesNo(o.value("connected")), ms > 0 ? QDateTime::fromMSecsSinceEpoch(ms).toString("HH:mm:ss") : QString()});
            }
            break;
        }
        case TableId::None: break;
    }
    return rows;
}

QStringList tableColumns(TableId id) {
    switch (id) {
        case TableId::Gateways:    return {"Node", "Address", "Sessions", "Uptime"};
        case TableId::BattleNodes: return {"Node", "Address", "Up", "Rooms", "Clients", "Queued", "Executed", "Uptime"};
        case TableId::Rooms:       return {"Room", "Size", "Node", "Phase", "Elapsed", "Humans", "Bots", "Connected", "Players"};
        case TableId::Registry:    return {"Account", "Name", "Owner", "State", "Room", "Battle node", "Connected", "Updated"};
        case TableId::None: break;
    }
    return {};
}

double ratio(double a, double b) { return (b > 0 && !units::isNull(a)) ? a / b * 100.0 : std::nan(""); }

double gaugeValue(ValueId id, const MetricsData& d) {
    switch (id) {
        case ValueId::CpuBusy: return d.latestValue("cpu_busy");
        case ValueId::SysLoad:
            if (!d.host.loadAvailable || d.host.cores <= 0) return std::nan("");
            return ratio(d.latestValue("load5"), d.host.cores);
        case ValueId::RamUsed: {
            double total = d.latestValue("mem_total");
            if (units::isNull(total) || total <= 0) total = d.host.memTotal;
            return ratio(d.latestValue("mem_used"), total);
        }
        case ValueId::SwapUsed: {
            double total = d.latestValue("swap_total");
            if (units::isNull(total)) total = d.host.swapTotal;
            if (!(total > 0)) return std::nan("");
            return ratio(d.latestValue("swap_used"), total);
        }
        case ValueId::RootFsUsed: {
            double v = d.latestValue("fs_used_pct." + d.host.rootFsMount);
            if (units::isNull(v)) {
                for (const FsInfo& f : d.fs)
                    if (f.mount == d.host.rootFsMount && f.total > 0) v = f.used / f.total * 100.0;
            }
            return v;
        }
        case ValueId::RttAvg: return d.latestValue("rtt_avg_ms");
        default: return std::nan("");
    }
}

QString statText(ValueId id, const MetricsData& d) {
    switch (id) {
        case ValueId::CpuCores:    return d.host.cores > 0 ? QString::number(d.host.cores) : "N/A";
        case ValueId::RamTotal:    return d.host.memTotal > 0 ? units::bytesIEC(d.host.memTotal, 0) : "N/A";
        case ValueId::SwapTotal:   return units::bytesIEC(d.host.swapTotal, 0);
        case ValueId::RootFsTotal: return d.host.rootFsTotal > 0 ? units::bytesIEC(d.host.rootFsTotal, 0) : "N/A";
        case ValueId::Uptime:      return units::duration(d.host.uptimeSec);
        case ValueId::PlayersOnline: return units::shortCount(d.latestValue("players_online"));
        case ValueId::RoomsActive: {
            double v = d.latestValue(d.role == "battle" ? "bn_rooms" : "rooms_active");
            if (units::isNull(v)) v = d.latestValue("rooms_active");
            if (units::isNull(v)) v = d.latestValue("bn_rooms");
            return units::shortCount(v);
        }
        default: return "N/A";
    }
}

QVector<Series> buildSeries(const PanelSpec& spec, const MetricsData& d) {
    QVector<Series> out;
    int idx = 0;
    auto add = [&](const QString& name, const QString& key, const QString& color, units::Unit unit, bool stacked, bool negate) {
        const QVector<double>* v = d.find(key);
        if (!v) return;
        Series s;
        s.name = name;
        s.color = color.isEmpty() ? theme::seriesColor(idx) : QColor(color);
        s.values = *v;
        if (negate) for (double& x : s.values) x = -x;
        s.unit = unit;
        s.stacked = stacked;
        s.fill = true;
        out.push_back(s);
        ++idx;
    };
    switch (spec.expand) {
        case Expand::None:
            for (const SeriesSpec& ss : spec.series) add(ss.name, ss.key, ss.color, ss.unit, ss.stacked, ss.negate);
            break;
        case Expand::NetRxTx: {
            QStringList ifaces = d.net;
            if (ifaces.isEmpty())
                for (auto it = d.series.constBegin(); it != d.series.constEnd(); ++it)
                    if (it.key().startsWith("net_rx.")) ifaces << it.key().mid(7);
            for (const QString& i : ifaces) add("Rx " + i, "net_rx." + i, QString(), units::Unit::BitsPerSec, false, false);
            for (const QString& i : ifaces) add("Tx " + i, "net_tx." + i, QString(), units::Unit::BitsPerSec, false, true);
            break;
        }
        case Expand::FsMounts: {
            QStringList mounts;
            for (const FsInfo& f : d.fs) mounts << f.mount;
            if (mounts.isEmpty())
                for (auto it = d.series.constBegin(); it != d.series.constEnd(); ++it)
                    if (it.key().startsWith("fs_used_pct.")) mounts << it.key().mid(12);
            for (const QString& m : mounts) add(m, "fs_used_pct." + m, QString(), units::Unit::Percent, false, false);
            break;
        }
    }
    return out;
}

} // namespace

DashboardPage::DashboardPage(QWidget* parent) : QScrollArea(parent) {
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    content_ = new QWidget();
    content_->setObjectName("page");
    content_->setAutoFillBackground(true);
    QPalette pal = content_->palette();
    pal.setColor(QPalette::Window, theme::pageBg);
    content_->setPalette(pal);
    layout_ = new QVBoxLayout(content_);
    layout_->setContentsMargins(12, 4, 12, 12);
    layout_->setSpacing(0);
    layout_->addStretch(1);
    setWidget(content_);
    rebuild("");
}

void DashboardPage::setExpandAll(bool expand) {
    expandAll_ = expand;
    for (RowInst& r : rows_) {
        if (expand) r.header->setOpen(true);
    }
}

DashboardPage::PanelInst DashboardPage::makePanel(const PanelSpec& spec) {
    PanelInst inst;
    inst.spec = spec;
    switch (spec.kind) {
        case PanelKind::Pressure: {
            auto* w = new PressureWidget();
            w->setThresholds(spec.warn, spec.crit);
            inst.widget = new PanelFrame(spec.title, w, spec.description);
            inst.update = [w](const MetricsData& d, int) {
                if (!d.host.psiAvailable) { w->setValues(std::nan(""), std::nan(""), std::nan("")); return; }
                w->setValues(d.latestValue("psi_cpu"), d.latestValue("psi_mem"), d.latestValue("psi_io"));
            };
            break;
        }
        case PanelKind::Gauge: {
            auto* g = new GaugeWidget();
            g->setRange(0, spec.max);
            g->setThresholds(spec.warn, spec.crit);
            if (spec.value == ValueId::RttAvg)
                g->setFormatter([](double v) { return QString::number(qint64(std::lround(v))); });
            else
                g->setFormatter([](double v) { return units::percent(v, 1); });
            inst.widget = new PanelFrame(spec.title, g, spec.description);
            const ValueId id = spec.value;
            inst.update = [g, id](const MetricsData& d, int) { g->setValue(gaugeValue(id, d)); };
            break;
        }
        case PanelKind::Stat: {
            auto* s = new StatWidget();
            inst.widget = new PanelFrame(spec.title, s, spec.description);
            const ValueId id = spec.value;
            inst.update = [s, id](const MetricsData& d, int) { s->setText(statText(id, d)); };
            break;
        }
        case PanelKind::StatBlock:
            return makeStatBlock(spec);
        case PanelKind::TimeSeries: {
            TimeSeriesWidget::Options o;
            o.unit = spec.unit;
            o.stacked = spec.stacked;
            o.fixedMin = spec.fixedMin;
            o.fixedMax = spec.fixedMax;
            auto* ts = new TimeSeriesWidget(o);
            inst.chart = ts;
            inst.widget = new PanelFrame(spec.title, ts, spec.description);
            const PanelSpec sp = spec;
            inst.update = [ts, sp](const MetricsData& d, int range) {
                double xMax = d.now > 0 ? d.now : (d.t.isEmpty() ? std::nan("") : d.t.last());
                if (!d.t.isEmpty()) xMax = std::max(xMax, d.t.last());
                const double xMin = units::isNull(xMax) ? std::nan("") : xMax - range;
                ts->setData(d.t, buildSeries(sp, d), xMin, xMax);
            };
            break;
        }
        case PanelKind::Table: {
            auto* t = new TableWidget(tableColumns(spec.table));
            inst.widget = new PanelFrame(spec.title, t, spec.description);
            const TableId id = spec.table;
            inst.update = [t, id](const MetricsData& d, int) { t->setRows(tableRows(id, d)); };
            break;
        }
    }
    return inst;
}

DashboardPage::PanelInst DashboardPage::makeStatBlock(const PanelSpec& spec) {
    // 2 x 3 tiles: CPU Cores, RAM Total, SWAP Total / RootFS Total, Uptime (spans 2).
    PanelInst inst;
    inst.spec = spec;
    auto* grid = new GridBody(6);
    grid->setObjectName("statBlock");
    const int tileH = (spec.h - theme::panelGap) / 2;
    struct Tile { const char* title; ValueId id; int cols; const char* desc; };
    const Tile tiles[] = {
        {"CPU Cores", ValueId::CpuCores, 2, "host.cores"},
        {"RAM Total", ValueId::RamTotal, 2, "host.memTotal"},
        {"SWAP Total", ValueId::SwapTotal, 2, "host.swapTotal"},
        {"RootFS Total", ValueId::RootFsTotal, 2, "host.rootFsTotal"},
        {"Uptime", ValueId::Uptime, 4, "host.uptimeSec"},
    };
    QVector<std::pair<StatWidget*, ValueId>> stats;
    for (const Tile& t : tiles) {
        auto* s = new StatWidget();
        auto* frame = new PanelFrame(t.title, s, t.desc);
        grid->addCell(frame, t.cols, tileH);
        stats.push_back({s, t.id});
    }
    grid->finish();
    inst.widget = grid;
    inst.update = [stats](const MetricsData& d, int) {
        for (const auto& p : stats) p.first->setText(statText(p.second, d));
    };
    return inst;
}

void DashboardPage::rebuild(const QString& role) {
    for (RowInst& r : rows_) {
        openState_[r.spec.title] = r.header->isOpen();
        layout_->removeWidget(r.header);
        layout_->removeWidget(r.body);
        r.header->deleteLater();
        r.body->deleteLater();
    }
    rows_.clear();

    const QVector<RowSpec> specs = dashboardRows();
    int pos = 0;
    for (const RowSpec& rs : specs) {
        if (!roleMatches(rs.roles, role)) continue;
        RowInst row;
        row.spec = rs;
        auto* body = new GridBody(24);
        int count = 0;
        for (const PanelSpec& ps : rs.panels) {
            if (!roleMatches(ps.roles, role)) continue;
            PanelInst inst = makePanel(ps);
            body->addCell(inst.widget, ps.w, ps.h);
            count += ps.count;
            row.panels.push_back(inst);
        }
        body->finish();
        body->setContentsMargins(0, 0, 0, 0);
        bool open = expandAll_ || rs.openByDefault;
        if (!expandAll_ && openState_.contains(rs.title)) open = openState_.value(rs.title);
        row.header = new RowHeader(rs.title, count, open);
        row.body = body;
        body->setVisible(open);
        // Spacer below the body so the next header is 8 px away.
        connect(row.header, &RowHeader::toggled, this, [body, this, title = rs.title](bool o) {
            body->setVisible(o);
            openState_[title] = o;
        });
        layout_->insertWidget(pos++, row.header);
        layout_->insertWidget(pos++, row.body);
        rows_.push_back(row);
    }
    builtRole_ = role;
    if (last_.valid) {
        for (RowInst& r : rows_)
            for (PanelInst& p : r.panels) p.update(last_, lastRange_);
    }
}

void DashboardPage::setData(const MetricsData& data, int rangeSec) {
    last_ = data;
    lastRange_ = rangeSec;
    if (data.role != builtRole_) rebuild(data.role);
    for (RowInst& r : rows_)
        for (PanelInst& p : r.panels) p.update(data, rangeSec);
}

int DashboardPage::plotWidthHint() const {
    for (const RowInst& r : rows_)
        for (const PanelInst& p : r.panels)
            if (p.chart && p.spec.w == 12 && p.chart->width() > 50) return p.chart->plotWidth();
    const int w = viewport()->width() - 24 - theme::panelGap;
    return std::max(100, w / 2 - 70);
}

} // namespace arena::monitor
