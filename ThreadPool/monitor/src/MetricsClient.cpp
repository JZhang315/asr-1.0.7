// MetricsClient.cpp - see MetricsClient.h.
#include "MetricsClient.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonValue>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

#include <functional>

namespace arena::monitor {

namespace {

double num(const QJsonValue& v, double fallback = std::nan("")) {
    return v.isDouble() ? v.toDouble() : fallback;
}

QVector<double> numArray(const QJsonValue& v) {
    QVector<double> out;
    const QJsonArray a = v.toArray();
    out.reserve(a.size());
    for (const QJsonValue& x : a) out.push_back(x.isDouble() ? x.toDouble() : std::nan(""));
    return out;
}

} // namespace

MetricsClient::MetricsClient(QObject* parent)
    : QObject(parent), nam_(new QNetworkAccessManager(this)) {}

void MetricsClient::setSource(const QString& source) {
    QString s = source.trimmed();
    while (s.endsWith('/')) s.chop(1);
    if (s == source_) return;
    source_ = s;
    ++generation_;          // drop replies of the previous source
    pending_ = 0;
    fixtureCache_.clear();
    fixturePath_.clear();
}

bool MetricsClient::parseMetrics(const QByteArray& json, MetricsData& out, QString* error) {
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (doc.isNull() || !doc.isObject()) {
        if (error) *error = "Invalid JSON: " + (pe.error == QJsonParseError::NoError ? QString("not an object") : pe.errorString());
        return false;
    }
    const QJsonObject o = doc.object();
    MetricsData d;
    d.node = o.value("node").toString();
    d.role = o.value("role").toString();
    d.hostname = o.value("hostname").toString();
    d.os = o.value("os").toString();
    d.version = o.value("version").toString();
    d.now = num(o.value("now"), 0);
    d.sampleSec = o.value("sampleSec").toInt();
    d.step = o.value("step").toInt();
    d.retentionSec = o.value("retentionSec").toInt();
    d.t = numArray(o.value("t"));
    const int n = d.t.size();

    const QJsonObject series = o.value("series").toObject();
    for (auto it = series.begin(); it != series.end(); ++it) {
        QVector<double> v = numArray(it.value());
        if (v.size() != n) {
            // Length mismatch: keep the tail / pad with null so indices line up with t.
            QVector<double> fixedLen(n, std::nan(""));
            const int copy = qMin(n, v.size());
            for (int i = 0; i < copy; ++i) fixedLen[n - copy + i] = v[v.size() - copy + i];
            v = fixedLen;
        }
        d.series.insert(it.key(), v);
    }
    const QJsonObject latest = o.value("latest").toObject();
    for (auto it = latest.begin(); it != latest.end(); ++it) d.latest.insert(it.key(), num(it.value()));

    const QJsonObject host = o.value("host").toObject();
    d.host.cores = host.value("cores").toInt();
    d.host.memTotal = num(host.value("memTotal"), 0);
    d.host.swapTotal = num(host.value("swapTotal"), 0);
    d.host.uptimeSec = num(host.value("uptimeSec"), std::nan(""));
    d.host.rootFsTotal = num(host.value("rootFsTotal"), 0);
    d.host.loadAvailable = host.value("loadAvailable").toBool(false);
    d.host.psiAvailable = host.value("psiAvailable").toBool(false);
    d.host.rootFsMount = host.value("rootFsMount").toString();

    for (const QJsonValue& fv : o.value("fs").toArray()) {
        const QJsonObject f = fv.toObject();
        FsInfo fi;
        fi.mount = f.value("mount").toString();
        fi.device = f.value("device").toString();
        fi.fstype = f.value("fstype").toString();
        fi.total = num(f.value("total"), 0);
        fi.used = num(f.value("used"), 0);
        d.fs.push_back(fi);
    }
    for (const QJsonValue& nv : o.value("net").toArray()) {
        const QString name = nv.toString();
        if (!name.isEmpty()) d.net.push_back(name);
    }
    if (d.host.rootFsMount.isEmpty() && !d.fs.isEmpty()) d.host.rootFsMount = d.fs.first().mount;
    d.valid = true;
    out = d;
    return true;
}

void MetricsClient::sliceToRange(MetricsData& d, int rangeSec) {
    if (d.t.isEmpty() || rangeSec <= 0) return;
    const double end = d.now > 0 ? d.now : d.t.last();
    const double start = end - rangeSec;
    int first = 0;
    while (first < d.t.size() && d.t[first] < start) ++first;
    if (first == 0) return;
    d.t = d.t.mid(first);
    for (auto it = d.series.begin(); it != d.series.end(); ++it) it.value() = it.value().mid(first);
}

void MetricsClient::refresh() {
    if (source_.isEmpty()) { emit failed("No node selected"); return; }
    if (isFixture()) { loadFixture(); return; }
    if (pending_ > 0) return;                        // a poll is still running

    const int gen = ++generation_;
    pending_ = 1;
    const QString path = QString("/api/metrics?range=%1&points=%2").arg(rangeSec_).arg(points_);
    QNetworkRequest req(QUrl(source_ + path));
    req.setTransferTimeout(10000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply* reply = nam_->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, gen]() {
        reply->deleteLater();
        if (gen != generation_) return;
        pending_ = 0;
        if (reply->error() != QNetworkReply::NoError) {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            QString msg = status > 0 ? QString("HTTP %1 for /api/metrics").arg(status) : reply->errorString();
            emit failed(msg);
            return;
        }
        QString err;
        MetricsData fresh;
        if (!parseMetrics(reply->readAll(), fresh, &err)) { emit failed(err); return; }
        // Keep previous cluster tables until the new ones arrive.
        fresh.stats = data_.stats;
        fresh.nodes = data_.nodes;
        fresh.rooms = data_.rooms;
        fresh.registry = data_.registry;
        incoming_ = std::move(fresh);
        startExtras(incoming_);
    });
}

void MetricsClient::requestJson(const QString& path, std::function<void(const QByteArray&)> onOk) {
    const int gen = generation_;
    ++pending_;
    QNetworkRequest req(QUrl(source_ + path));
    req.setTransferTimeout(10000);
    QNetworkReply* reply = nam_->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, gen, onOk]() {
        reply->deleteLater();
        if (gen != generation_) return;
        if (reply->error() == QNetworkReply::NoError) onOk(reply->readAll());
        finishOne();
    });
}

void MetricsClient::startExtras(MetricsData& fresh) {
    pending_ = 0;
    MetricsData* target = &incoming_;
    requestJson("/api/stats", [target](const QByteArray& b) {
        const QJsonDocument d = QJsonDocument::fromJson(b);
        if (d.isObject()) target->stats = d.object();
    });
    if (fresh.isLobby()) {
        requestJson("/api/nodes", [target](const QByteArray& b) {
            const QJsonDocument d = QJsonDocument::fromJson(b);
            if (d.isObject()) target->nodes = d.object();
        });
        requestJson("/api/rooms", [target](const QByteArray& b) {
            const QJsonDocument d = QJsonDocument::fromJson(b);
            if (d.isArray()) target->rooms = d.array();
        });
        requestJson("/api/registry", [target](const QByteArray& b) {
            const QJsonDocument d = QJsonDocument::fromJson(b);
            if (d.isArray()) target->registry = d.array();
        });
    }
}

void MetricsClient::finishOne() {
    if (--pending_ > 0) return;
    pending_ = 0;
    data_ = std::move(incoming_);
    incoming_ = MetricsData();
    emit updated();
}

void MetricsClient::loadFixture() {
    QString path = source_;
    path.remove(0, 5);                               // "file:"
    while (path.startsWith("//")) path.remove(0, 1); // file:///x -> /x
    if (fixtureCache_.isEmpty() || fixturePath_ != path) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            const QString err = "Cannot open fixture " + path + ": " + f.errorString();
            QTimer::singleShot(0, this, [this, err]() { emit failed(err); });
            return;
        }
        fixtureCache_ = f.readAll();
        fixturePath_ = path;
    }
    QString err;
    MetricsData fresh;
    if (!parseMetrics(fixtureCache_, fresh, &err)) {
        QTimer::singleShot(0, this, [this, err]() { emit failed(err); });
        return;
    }
    sliceToRange(fresh, rangeSec_);
    // Synthetic cluster tables so the lobby "Cluster" row has something to show offline.
    if (fresh.isLobby()) {
        QJsonObject nodes;
        nodes["gateways"] = QJsonArray{
            QJsonObject{{"nodeId", "gateway-1"}, {"addr", "10.0.0.11:7790"}, {"sessions", 2480}, {"upSec", 4233600}},
            QJsonObject{{"nodeId", "gateway-2"}, {"addr", "10.0.0.12:7790"}, {"sessions", 2465}, {"upSec", 4233500}}};
        nodes["battleNodes"] = QJsonArray{
            QJsonObject{{"nodeId", "battle-1"}, {"addr", "10.0.0.21:7801"}, {"rooms", 620}, {"clients", 2370}, {"queued", 1}, {"executed", 48123456}, {"up", true}, {"upSec", 4233600}},
            QJsonObject{{"nodeId", "battle-2"}, {"addr", "10.0.0.22:7802"}, {"rooms", 622}, {"clients", 2375}, {"queued", 0}, {"executed", 48001234}, {"up", true}, {"upSec", 4233590}}};
        fresh.nodes = nodes;
        QJsonArray rooms;
        for (int i = 0; i < 6; ++i)
            rooms.push_back(QJsonObject{{"id", 1000 + i}, {"size", (i % 3 == 0) ? 8 : 4}, {"node", i % 2 ? "battle-2" : "battle-1"},
                                        {"phase", 1}, {"elapsedSec", 120 + i * 37}, {"humans", 4}, {"bots", 0}, {"connected", 4},
                                        {"names", QJsonArray{"alice", "bob", "carol", "dave"}}});
        fresh.rooms = rooms;
        QJsonArray reg;
        for (int i = 0; i < 6; ++i)
            reg.push_back(QJsonObject{{"accountId", 501 + i}, {"name", QString("player%1").arg(i + 1)}, {"owner", i % 2 ? "gateway-2" : "gateway-1"},
                                      {"state", 4}, {"roomId", 1000 + i}, {"battleNode", i % 2 ? "battle-2" : "battle-1"}, {"connected", true},
                                      {"updatedMs", qint64(fresh.now) * 1000 - i * 1500}});
        fresh.registry = reg;
    }
    data_ = std::move(fresh);
    QTimer::singleShot(0, this, [this]() { emit updated(); });
}

} // namespace arena::monitor
