// MetricsClient.h - fetches /api/metrics (+ /api/stats and, on lobby nodes,
// /api/nodes, /api/rooms, /api/registry) from one Arena node over HTTP, or
// loads a JSON fixture file, and parses the result into MetricsData.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cmath>

class QNetworkAccessManager;
class QNetworkReply;

namespace arena::monitor {

struct HostInfo {
    int cores = 0;
    double memTotal = 0;
    double swapTotal = 0;
    double uptimeSec = 0;
    double rootFsTotal = 0;
    bool loadAvailable = false;
    bool psiAvailable = false;
    QString rootFsMount;
};

struct FsInfo {
    QString mount, device, fstype;
    double total = 0;
    double used = 0;
};

struct MetricsData {
    bool valid = false;
    QString node, role, hostname, os, version;
    double now = 0;
    int sampleSec = 0, step = 0, retentionSec = 0;
    QVector<double> t;                              // epoch seconds, ascending
    QMap<QString, QVector<double>> series;          // NaN = null
    QMap<QString, double> latest;                   // NaN = null
    HostInfo host;
    QVector<FsInfo> fs;
    QStringList net;

    // Extra endpoints (best effort; empty when not available).
    QJsonObject stats;
    QJsonObject nodes;
    QJsonArray rooms;
    QJsonArray registry;

    bool isLobby() const { return role == "lobby" || role == "all"; }
    bool has(const QString& key) const { return series.contains(key); }
    const QVector<double>* find(const QString& key) const {
        auto it = series.constFind(key);
        return it == series.constEnd() ? nullptr : &it.value();
    }
    double latestValue(const QString& key) const {
        auto it = latest.constFind(key);
        if (it != latest.constEnd()) return it.value();
        // Fall back to the last non-null sample of the series.
        if (const QVector<double>* s = find(key)) {
            for (int i = s->size() - 1; i >= 0; --i)
                if (!std::isnan(s->at(i))) return s->at(i);
        }
        return std::nan("");
    }
};

class MetricsClient : public QObject {
    Q_OBJECT
public:
    explicit MetricsClient(QObject* parent = nullptr);

    // Source is either "http://host:port" or "file:///path/to/fixture.json".
    void setSource(const QString& source);
    QString source() const { return source_; }
    bool isFixture() const { return source_.startsWith("file:", Qt::CaseInsensitive); }

    void setRange(int seconds) { rangeSec_ = seconds > 0 ? seconds : 3600; }
    void setPoints(int points) { points_ = qBound(10, points, 2000); }
    int range() const { return rangeSec_; }
    int points() const { return points_; }

    void refresh();                                 // asynchronous; emits updated() or failed()
    bool busy() const { return pending_ > 0; }
    const MetricsData& data() const { return data_; }

    static bool parseMetrics(const QByteArray& json, MetricsData& out, QString* error);

signals:
    void updated();
    void failed(const QString& error);

private:
    void loadFixture();
    void startExtras(MetricsData& fresh);
    void requestJson(const QString& path, std::function<void(const QByteArray&)> onOk);
    void finishOne();
    static void sliceToRange(MetricsData& d, int rangeSec);

    QNetworkAccessManager* nam_ = nullptr;
    QString source_;
    int rangeSec_ = 3600;
    int points_ = 300;
    int pending_ = 0;
    int generation_ = 0;
    MetricsData data_;                              // last good data
    MetricsData incoming_;                          // being assembled
    QByteArray fixtureCache_;
    QString fixturePath_;
};

} // namespace arena::monitor
