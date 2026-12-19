// virtualcity-media: photo upload/processing/download service (PROTOCOL.md §8).
//
//   PUT /v1/photos/{id}?uid=&exp=&sig=        signed upload (from the game server's takePhoto)
//   GET /v1/photos/{id}/{thumb|display}?exp=&sig=  signed download
//   GET /v1/health                             liveness (no auth)
//   GET /v1/metrics                            Bearer adminToken (Monitor)
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <deque>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>

#include "common/Config.h"
#include "common/Crypto.h"
#include "common/Json.h"
#include "common/Log.h"
#include "common/Stats.h"
#include "common/Time.h"
#include "db/Db.h"
#include "media/Image.h"
#include "media/Storage.h"

using namespace vc;
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace ssl = asio::ssl;
using tcp = asio::ip::tcp;

namespace {

struct MediaConfig {
    std::string baseDir, serverId = "media-01", bind = "0.0.0.0", certFile, keyFile, signingKey, adminToken, moderationMode = "pre";
    std::string logLevel = "info", logFile;
    int port = 9444, workers = 4, maxQueue = 64, retentionDays = 30, purgeIntervalSec = 3600, ioThreads = 2;
    int64_t maxUploadBytes = 2 * 1024 * 1024;
    media::ImageLimits limits;
    db::DbConfig db;
    media::StorageConfig storage;
    std::string path(const std::string& rel) const {
        std::filesystem::path p(rel);
        return p.is_absolute() || baseDir.empty() ? rel : (std::filesystem::path(baseDir) / p).string();
    }
};

MediaConfig loadConfig(const std::string& file) {
    using namespace ju;
    MediaConfig c;
    auto v = readJsonFile(file);
    const auto& o = v.as_object();
    c.baseDir = std::filesystem::absolute(file).parent_path().parent_path().string();
    static const json::object empty;
    auto sub = [&](const char* k) -> const json::object& { auto p = obj(o, k); return p ? *p : empty; };
    c.serverId = str(o, "serverId", c.serverId);
    c.bind = str(o, "bind", c.bind);
    c.port = static_cast<int>(i64(o, "port", c.port));
    c.ioThreads = static_cast<int>(i64(o, "ioThreads", c.ioThreads));
    c.certFile = c.path(str(sub("tls"), "certFile", "certs/server.crt"));
    c.keyFile = c.path(str(sub("tls"), "keyFile", "certs/server.key"));
    c.signingKey = str(o, "signingKey");
    c.adminToken = str(o, "adminToken");
    if (const char* k = std::getenv("VC_MEDIA_SIGNING_KEY")) c.signingKey = k;
    if (const char* k = std::getenv("VC_MEDIA_ADMIN_TOKEN")) c.adminToken = k;
    c.moderationMode = str(o, "moderationMode", c.moderationMode);
    c.maxUploadBytes = i64(o, "maxUploadBytes", c.maxUploadBytes);
    c.limits.maxSide = static_cast<int>(i64(o, "maxSide", c.limits.maxSide));
    c.limits.maxPixels = i64(o, "maxPixels", c.limits.maxPixels);
    c.limits.displayMaxSide = static_cast<int>(i64(o, "displayMaxSide", c.limits.displayMaxSide));
    c.limits.thumbMaxSide = static_cast<int>(i64(o, "thumbMaxSide", c.limits.thumbMaxSide));
    c.workers = static_cast<int>(i64(o, "workers", c.workers));
    c.maxQueue = static_cast<int>(i64(o, "maxQueue", c.maxQueue));
    c.retentionDays = static_cast<int>(i64(o, "retentionDays", c.retentionDays));
    c.purgeIntervalSec = static_cast<int>(i64(o, "purgeIntervalSec", c.purgeIntervalSec));
    c.db = dbConfigFromJson(sub("database"), [&](const std::string& p) { return c.path(p); });
    const auto& s = sub("storage");
    c.storage.type = str(s, "type", "s3");
    c.storage.endpoint = str(s, "endpoint", c.storage.endpoint);
    c.storage.bucket = str(s, "bucket", c.storage.bucket);
    c.storage.region = str(s, "region", c.storage.region);
    c.storage.accessKey = str(s, "accessKey");
    c.storage.secretKey = str(s, "secretKey");
    if (const char* k = std::getenv("VC_S3_ACCESS_KEY")) c.storage.accessKey = k;
    if (const char* k = std::getenv("VC_S3_SECRET_KEY")) c.storage.secretKey = k;
    c.storage.caFile = str(s, "caFile").empty() ? "" : c.path(str(s, "caFile"));
    c.storage.path = c.path(str(s, "path", c.storage.path));
    c.storage.timeoutSec = static_cast<int>(i64(s, "timeoutSec", c.storage.timeoutSec));
    c.logLevel = str(sub("log"), "level", "info");
    c.logFile = str(sub("log"), "file", "");
    if (c.signingKey.size() < 32) throw std::runtime_error("signingKey must be >= 32 chars and identical to the game servers' photos.signingKey");
    if (c.adminToken.size() < 16) throw std::runtime_error("adminToken must be >= 16 chars");
    if (c.moderationMode != "pre" && c.moderationMode != "post") throw std::runtime_error("moderationMode must be pre or post");
    return c;
}

std::string queryParam(std::string_view target, std::string_view key) {
    auto q = target.find('?');
    if (q == std::string_view::npos) return {};
    auto qs = target.substr(q + 1);
    while (!qs.empty()) {
        auto amp = qs.find('&');
        auto part = qs.substr(0, amp);
        auto eq = part.find('=');
        if (eq != std::string_view::npos && part.substr(0, eq) == key) return std::string(part.substr(eq + 1));
        if (amp == std::string_view::npos) break;
        qs = qs.substr(amp + 1);
    }
    return {};
}

bool parseI64(const std::string& s, int64_t& out) {
    if (s.empty() || s.size() > 19) return false;
    for (char c : s) if (c < '0' || c > '9') return false;
    out = std::stoll(s);
    return true;
}

// ---------------------------------------------------------------------------------------------
struct Metrics {
    std::atomic<uint64_t> uploadsOk{0}, uploadsFailed{0}, uploadsRejected{0}, bytesIn{0}, downloads{0}, bytesOut{0};
    std::atomic<uint64_t> storageErrors{0}, purged{0}, stalled{0};
    std::atomic<double> procAvgMs{0}, procMaxMs{0}, storageLatencyMs{0};
    std::atomic<int64_t> queue{0}, lastPurgeMs{0};
    std::atomic<bool> storageOk{true};
    RateTracker upRate, downRate;
    std::mutex rateMutex;
};

class Media {
public:
    explicit Media(MediaConfig cfg) : cfg_(std::move(cfg)), pool_(static_cast<size_t>(std::max(1, cfg_.workers))) {
        storage_ = media::makeStorage(cfg_.storage);
        storage_->init();
        auto c = db::connect(cfg_.db);
        db::migrate(*c);
    }
    ~Media() { pool_.join(); }

    const MediaConfig& cfg() const { return cfg_; }
    Metrics& metrics() { return m_; }

    // Runs `job` on a worker thread with that thread's DB connection; returns false if the queue is full.
    template <class F> bool submit(F&& job) {
        if (m_.queue.load() >= cfg_.maxQueue) return false;
        m_.queue++;
        asio::post(pool_, [this, job = std::forward<F>(job)]() mutable {
            m_.queue--;
            try { job(conn()); } catch (const std::exception& e) { log::error("media job failed: {}", e.what()); }
        });
        return true;
    }

    db::Connection& conn() {
        thread_local std::unique_ptr<db::Connection> c;
        thread_local int failures = 0;
        if (!c) {
            try { c = db::connect(cfg_.db); failures = 0; }
            catch (...) { ++failures; throw; }
        }
        return *c;
    }
    media::Storage& storage() { return *storage_; }

    bool verify(const std::string& msg, const std::string& sig) const {
        return sig.size() == 64 && crypto::constantTimeEquals(crypto::hmacSha256Hex(cfg_.signingKey, msg), sig);
    }

    // Short-lived cache of photo status for downloads (deleted photos must stop being served quickly).
    std::optional<std::string> cachedStatus(int64_t id) {
        std::lock_guard lk(cacheMutex_);
        auto it = statusCache_.find(id);
        if (it == statusCache_.end() || time::secondsSince(it->second.second) > 5) return std::nullopt; // deleted photos stop being served within 5 s
        return it->second.first;
    }
    void putStatus(int64_t id, std::string st) {
        std::lock_guard lk(cacheMutex_);
        if (statusCache_.size() > 100000) statusCache_.clear();
        statusCache_[id] = {std::move(st), time::now()};
    }

    void purge() {
        int64_t now = time::wallMs();
        auto& c = conn();
        auto stalled = c.query("UPDATE photos SET status='failed', updated_at=? WHERE status IN ('uploading','processing') AND updated_at<?",
                               {now, now - 3600LL * 1000}).affected;
        m_.stalled += static_cast<uint64_t>(stalled);
        int64_t cutoff = now - static_cast<int64_t>(cfg_.retentionDays) * 86400LL * 1000;
        auto rows = c.query("SELECT id FROM photos WHERE status IN ('deleted','rejected','failed') AND purged=0 AND updated_at<? LIMIT 500", {cutoff});
        uint64_t n = 0;
        for (auto& r : rows.rows) {
            int64_t id = r.i64(0);
            try {
                storage_->remove("photos/" + std::to_string(id) + "/thumb.jpg");
                storage_->remove("photos/" + std::to_string(id) + "/display.jpg");
                c.query("UPDATE photos SET purged=1, image=NULL WHERE id=?", {id});
                ++n;
            } catch (const std::exception& e) {
                m_.storageErrors++;
                log::warn("purge of photo {} failed: {}", id, e.what());
                break;
            }
        }
        m_.purged += n;
        m_.lastPurgeMs = now;
        if (n || stalled) log::info("purge: {} files removed, {} stalled uploads marked failed", n, stalled);
    }

    void healthTick() {
        auto t0 = time::now();
        bool ok = storage_->health();
        m_.storageLatencyMs = time::secondsSince(t0) * 1000.0;
        m_.storageOk = ok;
        std::lock_guard lk(m_.rateMutex);
        m_.upRate.sample(m_.uploadsOk + m_.uploadsFailed + m_.uploadsRejected);
        m_.downRate.sample(m_.downloads);
    }

private:
    MediaConfig cfg_;
    asio::thread_pool pool_;
    std::unique_ptr<media::Storage> storage_;
    Metrics m_;
    std::mutex cacheMutex_;
    std::unordered_map<int64_t, std::pair<std::string, time::TimePoint>> statusCache_;
};

// ---------------------------------------------------------------------------------------------
class Session : public std::enable_shared_from_this<Session> {
public:
    Session(tcp::socket s, ssl::context& ctx, Media& m) : stream_(std::move(s), ctx), media_(m) {}
    void start() {
        beast::get_lowest_layer(stream_).expires_after(std::chrono::seconds(15));
        stream_.async_handshake(ssl::stream_base::server, [self = shared_from_this()](beast::error_code ec) {
            if (!ec) self->readHeader();
        });
    }

private:
    void readHeader() {
        parser_.emplace();
        // No limit while parsing headers (Beast would fail the header read on a large Content-Length before we could
        // answer 413); the limit is applied in onHeader() before the body is read.
        parser_->body_limit(boost::none);
        beast::get_lowest_layer(stream_).expires_after(std::chrono::seconds(30));
        http::async_read_header(stream_, buf_, *parser_, [self = shared_from_this()](beast::error_code ec, size_t) {
            if (ec) { self->close(); return; }
            self->onHeader();
        });
    }

    void onHeader() {
        auto& req = parser_->get();
        target_ = std::string(req.target());
        path_ = target_.substr(0, target_.find('?'));
        method_ = req.method();
        keepAlive_ = req.keep_alive();
        if (method_ == http::verb::put) {
            bool expectContinue = beast::iequals(req[http::field::expect], "100-continue");
            auto len = parser_->content_length();
            if (!len) { rejectEarly(http::status::length_required, "Content-Length required", expectContinue); return; }
            if (*len > static_cast<uint64_t>(media_.cfg().maxUploadBytes)) {
                media_.metrics().uploadsRejected++;
                rejectEarly(http::status::payload_too_large, "image larger than " + std::to_string(media_.cfg().maxUploadBytes) + " bytes", expectContinue);
                return;
            }
            parser_->body_limit(static_cast<uint64_t>(media_.cfg().maxUploadBytes));
            sigError_ = checkUploadSig();
            if (sigError_ && expectContinue) { rejectEarly(sigError_->first, sigError_->second, true); return; } // body never sent
            auto readBody = [self = shared_from_this()] {
                beast::get_lowest_layer(self->stream_).expires_after(std::chrono::seconds(120)); // slow 3G uploads
                http::async_read(self->stream_, self->buf_, *self->parser_, [self](beast::error_code ec, size_t) {
                    if (ec) {
                        if (ec == http::error::body_limit) self->rejectEarly(http::status::payload_too_large, "image too large", false);
                        else self->close();
                        return;
                    }
                    // A signature error is answered only after draining the (size-capped) body: closing while the client
                    // is still sending would reset the connection and lose the response.
                    if (self->sigError_) { self->reply(self->sigError_->first, err(self->sigError_->second), false); return; }
                    self->handleUpload();
                });
            };
            if (expectContinue) { // RFC 9110: tell the client to send the body now
                auto cont = std::make_shared<http::response<http::empty_body>>(http::status::continue_, 11);
                http::async_write(stream_, *cont, [self = shared_from_this(), cont, readBody](beast::error_code ec, size_t) {
                    if (ec) { self->close(); return; }
                    readBody();
                });
            } else {
                readBody();
            }
            return;
        }
        // GET/HEAD: no body expected
        parser_->body_limit(4096);
        http::async_read(stream_, buf_, *parser_, [self = shared_from_this()](beast::error_code ec, size_t) {
            if (ec) { self->close(); return; }
            self->route();
        });
    }

    static std::string err(const std::string& m) { return json::serialize(json::object{{"error", m}}); }

    // Returns an error (status, message) or nullopt when the signed upload URL is valid.
    std::optional<std::pair<http::status, std::string>> checkUploadSig() {
        static const std::string prefix = "/v1/photos/";
        int64_t id = 0, uid = 0, exp = 0;
        if (path_.rfind(prefix, 0) != 0 || !parseI64(path_.substr(prefix.size()), id)) return std::make_pair(http::status::not_found, std::string("not found"));
        auto sig = queryParam(target_, "sig");
        if (!parseI64(queryParam(target_, "uid"), uid) || !parseI64(queryParam(target_, "exp"), exp) ||
            !media_.verify("up|" + std::to_string(id) + "|" + std::to_string(uid) + "|" + std::to_string(exp), sig)) {
            media_.metrics().uploadsRejected++;
            return std::make_pair(http::status::unauthorized, std::string("invalid signature"));
        }
        if (exp < time::wallMs() / 1000) {
            media_.metrics().uploadsRejected++;
            return std::make_pair(http::status::unauthorized, std::string("upload URL expired"));
        }
        photoId_ = id;
        userId_ = uid;
        return std::nullopt;
    }

    void handleUpload() {
        auto body = std::make_shared<std::string>(std::move(parser_->get().body()));
        auto self = shared_from_this();
        int64_t id = photoId_, uid = userId_;
        Media& m = media_;
        m.metrics().bytesIn += body->size();
        bool queued = m.submit([self, body, id, uid, &m](db::Connection& c) {
            auto respond = [&](http::status st, std::string b) {
                asio::post(self->stream_.get_executor(), [self, st, b = std::move(b)] { self->reply(st, b, self->keepAlive_); });
            };
            int64_t now = time::wallMs();
            try {
                auto r = c.query("SELECT user_id, status FROM photos WHERE id=?", {id});
                if (r.empty() || r.first().i64(0) != uid) { m.metrics().uploadsRejected++; respond(http::status::not_found, err("unknown photo")); return; }
                if (c.query("UPDATE photos SET status='processing', updated_at=? WHERE id=? AND status='uploading'", {now, id}).affected == 0) {
                    m.metrics().uploadsRejected++;
                    respond(http::status::conflict, err("photo already uploaded (" + r.first().str(1) + ")"));
                    return;
                }
                auto t0 = time::now();
                media::ProcessedImage img;
                try {
                    img = media::processImage(*body, m.cfg().limits);
                } catch (const media::ImageError& e) {
                    c.query("UPDATE photos SET status='uploading', updated_at=? WHERE id=?", {now, id}); // client may retry
                    m.metrics().uploadsRejected++;
                    respond(static_cast<http::status>(e.httpStatus), err(e.what()));
                    return;
                }
                try {
                    m.storage().put("photos/" + std::to_string(id) + "/display.jpg", img.display, "image/jpeg");
                    m.storage().put("photos/" + std::to_string(id) + "/thumb.jpg", img.thumb, "image/jpeg");
                } catch (const std::exception& e) {
                    c.query("UPDATE photos SET status='uploading', updated_at=? WHERE id=?", {now, id});
                    m.metrics().storageErrors++;
                    m.metrics().uploadsFailed++;
                    log::error("storage put for photo {} failed: {}", id, e.what());
                    respond(http::status::service_unavailable, err("storage unavailable, retry later"));
                    return;
                }
                double ms = time::secondsSince(t0) * 1000.0;
                auto& mt = m.metrics();
                mt.procAvgMs = mt.procAvgMs.load() * 0.9 + ms * 0.1;
                if (ms > mt.procMaxMs.load()) mt.procMaxMs = ms;
                std::string status = m.cfg().moderationMode == "post" ? "approved" : "pending";
                int64_t bytes = static_cast<int64_t>(img.display.size() + img.thumb.size());
                c.query("UPDATE photos SET status=?, width=?, height=?, bytes=?, storage_key=?, reviewed=0, purged=0, updated_at=? WHERE id=?",
                        {status, img.width, img.height, bytes, "photos/" + std::to_string(id) + "/", time::wallMs(), id});
                m.putStatus(id, status);
                mt.uploadsOk++;
                log::info("photo {} uploaded by user {}: {} {}x{} -> {}x{} ({} B) in {:.1f} ms, status {}", id, uid, img.format,
                          img.srcWidth, img.srcHeight, img.width, img.height, bytes, ms, status);
                respond(http::status::ok, json::serialize(json::object{{"photoId", id}, {"status", status}, {"width", img.width},
                                                                         {"height", img.height}, {"bytes", bytes}}));
            } catch (const std::exception& e) {
                m.metrics().uploadsFailed++;
                log::error("upload of photo {} failed: {}", id, e.what());
                try { c.query("UPDATE photos SET status='uploading', updated_at=? WHERE id=? AND status='processing'", {now, id}); } catch (...) {}
                respond(http::status::internal_server_error, err("internal error"));
            }
        });
        if (!queued) reply(http::status::service_unavailable, err("server busy, retry later"), false);
    }

    void route() {
        if (method_ != http::verb::get && method_ != http::verb::head) { reply(http::status::method_not_allowed, err("method not allowed"), false); return; }
        if (path_ == "/v1/health") {
            reply(http::status::ok, json::serialize(json::object{{"ok", true}, {"serverId", media_.cfg().serverId},
                                                                 {"storage", json::object{{"type", media_.storage().type()}, {"ok", media_.metrics().storageOk.load()}}}}),
                  keepAlive_);
            return;
        }
        if (path_ == "/v1/metrics") {
            auto& req = parser_->get();
            std::string auth(req[http::field::authorization]);
            std::string tok = auth.rfind("Bearer ", 0) == 0 ? auth.substr(7) : "";
            if (tok.empty() || !crypto::constantTimeEquals(tok, media_.cfg().adminToken)) { reply(http::status::unauthorized, err("unauthorized"), false); return; }
            reply(http::status::ok, metricsJson(), keepAlive_);
            return;
        }
        // /v1/photos/{id}/{variant}
        static const std::string prefix = "/v1/photos/";
        if (path_.rfind(prefix, 0) != 0) { reply(http::status::not_found, err("not found"), false); return; }
        auto rest = path_.substr(prefix.size());
        auto slash = rest.find('/');
        int64_t id = 0, exp = 0;
        std::string variant = slash == std::string::npos ? "" : rest.substr(slash + 1);
        if (slash == std::string::npos || !parseI64(rest.substr(0, slash), id) || (variant != "thumb" && variant != "display")) {
            reply(http::status::not_found, err("not found"), false);
            return;
        }
        if (!parseI64(queryParam(target_, "exp"), exp) ||
            !media_.verify("get|" + std::to_string(id) + "|" + variant + "|" + std::to_string(exp), queryParam(target_, "sig"))) {
            reply(http::status::unauthorized, err("invalid signature"), false);
            return;
        }
        if (exp < time::wallMs() / 1000) { reply(http::status::unauthorized, err("URL expired"), false); return; }
        auto self = shared_from_this();
        Media& m = media_;
        bool head = method_ == http::verb::head;
        bool queued = m.submit([self, id, variant, &m, head](db::Connection& c) {
            auto respond = [&](http::status st, std::string b, std::string ct) {
                asio::post(self->stream_.get_executor(), [self, st, b = std::move(b), ct = std::move(ct), head] {
                    self->reply(st, std::move(b), self->keepAlive_, ct, head);
                });
            };
            try {
                auto st = m.cachedStatus(id);
                if (!st) {
                    auto r = c.query("SELECT status, purged FROM photos WHERE id=?", {id});
                    st = r.empty() ? std::string("missing") : (r.first().i64(1) ? std::string("purged") : r.first().str(0));
                    m.putStatus(id, *st);
                }
                if (*st == "deleted" || *st == "missing" || *st == "purged" || *st == "uploading" || *st == "processing" || *st == "failed") {
                    respond(http::status::not_found, err("not found"), "application/json");
                    return;
                }
                auto data = m.storage().get("photos/" + std::to_string(id) + "/" + variant + ".jpg");
                if (!data) { respond(http::status::not_found, err("not found"), "application/json"); return; }
                m.metrics().downloads++;
                m.metrics().bytesOut += data->size();
                respond(http::status::ok, std::move(*data), "image/jpeg");
            } catch (const std::exception& e) {
                m.metrics().storageErrors++;
                log::error("download of photo {} failed: {}", id, e.what());
                respond(http::status::service_unavailable, err("storage unavailable"), "application/json");
            }
        });
        if (!queued) reply(http::status::service_unavailable, err("server busy"), false);
    }

    std::string metricsJson() {
        auto& m = media_.metrics();
        double upPerMin, downPerMin;
        {
            std::lock_guard lk(m.rateMutex);
            upPerMin = m.upRate.perMin();
            downPerMin = m.downRate.perMin();
        }
        auto r2 = [](double v) { return std::round(v * 100.0) / 100.0; };
        return json::serialize(json::object{
            {"serverId", media_.cfg().serverId}, {"timestampMs", time::wallMs()}, {"version", VC_VERSION},
            {"moderationMode", media_.cfg().moderationMode},
            {"uploads", json::object{{"ok", m.uploadsOk.load()}, {"failed", m.uploadsFailed.load()}, {"rejected", m.uploadsRejected.load()},
                                     {"bytesIn", m.bytesIn.load()}, {"perMin", r2(upPerMin)}}},
            {"downloads", json::object{{"count", m.downloads.load()}, {"bytesOut", m.bytesOut.load()}, {"perMin", r2(downPerMin)}}},
            {"processing", json::object{{"avgMs", r2(m.procAvgMs.load())}, {"maxMs", r2(m.procMaxMs.load())}, {"queue", m.queue.load()},
                                        {"workers", media_.cfg().workers}, {"maxQueue", media_.cfg().maxQueue}}},
            {"storage", json::object{{"type", media_.storage().type()}, {"ok", m.storageOk.load()}, {"lastLatencyMs", r2(m.storageLatencyMs.load())},
                                     {"errors", m.storageErrors.load()}, {"objects", nullptr}}},
            {"purge", json::object{{"lastRunMs", m.lastPurgeMs.load() ? json::value(m.lastPurgeMs.load()) : json::value(nullptr)},
                                   {"purged", m.purged.load()}, {"stalled", m.stalled.load()}, {"retentionDays", media_.cfg().retentionDays}}}});
    }

    void reply(http::status st, std::string body, bool keepAlive, const std::string& ct = "application/json", bool headOnly = false) {
        auto res = std::make_shared<http::response<http::string_body>>(st, 11);
        res->set(http::field::server, "virtualcity-media");
        res->set(http::field::content_type, ct);
        res->set("X-Content-Type-Options", "nosniff");
        if (ct == "image/jpeg") {
            res->set(http::field::cache_control, "private, max-age=300");
            res->set(http::field::etag, "\"" + crypto::sha256Hex(body).substr(0, 16) + "\"");
            res->set(http::field::content_disposition, "inline");
        } else {
            res->set(http::field::cache_control, "no-store");
        }
        res->keep_alive(keepAlive);
        size_t len = body.size();
        if (!headOnly) res->body() = std::move(body);
        res->content_length(len);
        auto self = shared_from_this();
        http::async_write(stream_, *res, [self, res, keepAlive](beast::error_code ec, size_t) {
            if (ec || !keepAlive) { self->close(); return; }
            self->readHeader();
        });
    }

    // Final error before the body was read. With "Expect: 100-continue" the client has not sent the body; otherwise it may
    // still be sending, so after the response we read and discard what arrives for a short time ("lingering close")
    // instead of closing at once, which would reset the connection and destroy the response.
    void rejectEarly(http::status st, const std::string& msg, bool clientWaitsForContinue) {
        auto res = std::make_shared<http::response<http::string_body>>(st, 11);
        res->set(http::field::server, "virtualcity-media");
        res->set(http::field::content_type, "application/json");
        res->set(http::field::cache_control, "no-store");
        res->keep_alive(false);
        res->body() = err(msg);
        res->prepare_payload();
        http::async_write(stream_, *res, [self = shared_from_this(), res, clientWaitsForContinue](beast::error_code ec, size_t) {
            if (ec || clientWaitsForContinue) { self->close(); return; }
            self->lingerDrained_ = 0;
            beast::get_lowest_layer(self->stream_).expires_after(std::chrono::seconds(5));
            self->linger();
        });
    }
    void linger() {
        stream_.async_read_some(asio::buffer(drain_), [self = shared_from_this()](beast::error_code ec, size_t n) {
            self->lingerDrained_ += n;
            if (ec || self->lingerDrained_ > 8u * 1024 * 1024) { self->close(); return; }
            self->linger();
        });
    }

    void close() {
        beast::get_lowest_layer(stream_).expires_after(std::chrono::seconds(2));
        stream_.async_shutdown([self = shared_from_this()](beast::error_code) {
            beast::error_code ec;
            beast::get_lowest_layer(self->stream_).socket().close(ec);
        });
    }

    beast::ssl_stream<beast::tcp_stream> stream_;
    Media& media_;
    beast::flat_buffer buf_;
    std::optional<http::request_parser<http::string_body>> parser_;
    std::string target_, path_;
    http::verb method_{};
    bool keepAlive_ = false;
    int64_t photoId_ = 0, userId_ = 0;
    std::optional<std::pair<http::status, std::string>> sigError_;
    std::array<char, 65536> drain_{};
    size_t lingerDrained_ = 0;
};

} // namespace

int main(int argc, char** argv) {
    std::string configPath = "config/media.json";
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if ((a == "--config" || a == "-c") && i + 1 < argc) configPath = argv[++i];
        else if (a == "--version") { std::cout << VC_VERSION << "\n"; return 0; }
        else { std::cout << "Usage: virtualcity-media [--config config/media.json]\n"; return a == "--help" ? 0 : 2; }
    }
    std::unique_ptr<Media> media;
    MediaConfig cfg;
    try {
        cfg = loadConfig(configPath);
        log::init(log::parseLevel(cfg.logLevel), cfg.logFile.empty() ? "" : cfg.path(cfg.logFile));
        log::info("Virtual City media service {} starting (id={}, storage={}, moderation={})", VC_VERSION, cfg.serverId, cfg.storage.type, cfg.moderationMode);
        media = std::make_unique<Media>(cfg);
    } catch (const std::exception& e) {
        std::cerr << "startup failed: " << e.what() << "\n";
        return 1;
    }
    asio::io_context io;
    ssl::context tls(ssl::context::tls_server);
    tls.set_options(ssl::context::default_workarounds | ssl::context::no_sslv2 | ssl::context::no_sslv3 | ssl::context::no_tlsv1 | ssl::context::no_tlsv1_1);
    SSL_CTX_set_min_proto_version(tls.native_handle(), TLS1_2_VERSION);
    tls.use_certificate_chain_file(cfg.certFile);
    tls.use_private_key_file(cfg.keyFile, ssl::context::pem);
    tcp::acceptor acc(io, tcp::endpoint(asio::ip::make_address(cfg.bind), static_cast<unsigned short>(cfg.port)));
    std::function<void()> accept = [&] {
        acc.async_accept(asio::make_strand(io), [&](beast::error_code ec, tcp::socket s) {
            if (ec == asio::error::operation_aborted) return;
            if (!ec) std::make_shared<Session>(std::move(s), tls, *media)->start();
            accept();
        });
    };
    accept();
    // storage health + rate sampling on a dedicated thread (a hung storage call must never block request handling)
    std::atomic<bool> running{true};
    std::thread healthThread([&] {
        while (running) {
            media->healthTick();
            for (int i = 0; i < 10 && running; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
    asio::steady_timer purgeTimer(io);
    std::function<void()> purge = [&] {
        purgeTimer.expires_after(std::chrono::seconds(std::max(10, cfg.purgeIntervalSec)));
        purgeTimer.async_wait([&](beast::error_code ec) {
            if (ec) return;
            media->submit([&m = *media](db::Connection&) { m.purge(); });
            purge();
        });
    };
    media->submit([&m = *media](db::Connection&) { m.purge(); });
    purge();
    asio::signal_set signals(io, SIGINT, SIGTERM);
    signals.async_wait([&](beast::error_code, int) {
        log::info("media service stopping");
        beast::error_code ec;
        acc.close(ec);
        purgeTimer.cancel();
        io.stop();
    });
    log::info("media endpoint https://{}:{}/v1/", cfg.bind, cfg.port);
    std::vector<std::thread> threads;
    for (int i = 0; i < std::max(1, cfg.ioThreads); ++i) threads.emplace_back([&] { io.run(); });
    for (auto& t : threads) t.join();
    running = false;
    healthThread.join();
    media.reset();
    log::info("bye");
    return 0;
}
