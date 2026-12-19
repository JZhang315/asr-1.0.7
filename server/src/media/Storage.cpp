// Storage backends: S3 API (AWS Signature V4; used with SeaweedFS) and plain filesystem.
#include "media/Storage.h"

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>

#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "common/Crypto.h"

namespace vc::media {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace ssl = asio::ssl;
using tcp = asio::ip::tcp;
namespace fs = std::filesystem;

namespace {

std::string uriEncode(const std::string& s, bool keepSlash) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || (keepSlash && c == '/')) o.push_back(static_cast<char>(c));
        else { o.push_back('%'); o.push_back(hex[c >> 4]); o.push_back(hex[c & 15]); }
    }
    return o;
}

class S3Storage : public Storage {
public:
    explicit S3Storage(StorageConfig c) : cfg_(std::move(c)) {
        auto p = cfg_.endpoint.find("://");
        if (p == std::string::npos) throw StorageError("storage.endpoint must be http(s)://host:port");
        scheme_ = cfg_.endpoint.substr(0, p);
        std::string rest = cfg_.endpoint.substr(p + 3);
        if (auto sl = rest.find('/'); sl != std::string::npos) rest = rest.substr(0, sl);
        hostHeader_ = rest;
        if (auto col = rest.rfind(':'); col != std::string::npos) { host_ = rest.substr(0, col); port_ = rest.substr(col + 1); }
        else { host_ = rest; port_ = scheme_ == "https" ? "443" : "80"; }
        if (scheme_ == "https") {
            tls_ = std::make_unique<ssl::context>(ssl::context::tls_client);
            tls_->set_verify_mode(ssl::verify_peer);
            if (!cfg_.caFile.empty()) tls_->load_verify_file(cfg_.caFile); else tls_->set_default_verify_paths();
        } else if (scheme_ != "http") {
            throw StorageError("storage.endpoint scheme must be http or https");
        }
        if (cfg_.accessKey.empty() || cfg_.secretKey.empty()) throw StorageError("storage.accessKey/secretKey required for s3");
    }
    std::string type() const override { return "s3"; }

    void init() override {
        auto r = request(http::verb::head, "", "", "");
        if (r.result() == http::status::ok) return;
        auto c = request(http::verb::put, "", "", "");
        if (c.result() != http::status::ok && c.result() != http::status::conflict)
            throw StorageError("cannot create bucket " + cfg_.bucket + ": HTTP " + std::to_string(c.result_int()));
    }
    void put(const std::string& key, const std::string& data, const std::string& ct) override {
        auto r = request(http::verb::put, key, data, ct);
        if (r.result() != http::status::ok) throw StorageError("S3 PUT " + key + " failed: HTTP " + std::to_string(r.result_int()));
    }
    std::optional<std::string> get(const std::string& key) override {
        auto r = request(http::verb::get, key, "", "");
        if (r.result() == http::status::not_found) return std::nullopt;
        if (r.result() != http::status::ok) throw StorageError("S3 GET " + key + " failed: HTTP " + std::to_string(r.result_int()));
        return std::move(r.body());
    }
    void remove(const std::string& key) override {
        auto r = request(http::verb::delete_, key, "", "");
        if (r.result() != http::status::no_content && r.result() != http::status::ok && r.result() != http::status::not_found)
            throw StorageError("S3 DELETE " + key + " failed: HTTP " + std::to_string(r.result_int()));
    }
    bool health() override {
        try { return request(http::verb::head, "", "", "").result() == http::status::ok; } catch (...) { return false; }
    }

private:
    http::response<http::string_body> request(http::verb method, const std::string& key, const std::string& body, const std::string& ct) {
        // ---- AWS Signature Version 4
        std::time_t now = std::time(nullptr);
        std::tm tm{};
#ifdef _WIN32
        gmtime_s(&tm, &now);
#else
        gmtime_r(&now, &tm);
#endif
        char amzDate[32], dateStamp[16];
        std::strftime(amzDate, sizeof amzDate, "%Y%m%dT%H%M%SZ", &tm);
        std::strftime(dateStamp, sizeof dateStamp, "%Y%m%d", &tm);
        std::string uri = "/" + uriEncode(cfg_.bucket, false) + (key.empty() ? "" : "/" + uriEncode(key, true));
        std::string payloadHash = crypto::sha256Hex(body);
        std::string canonicalHeaders = "host:" + hostHeader_ + "\nx-amz-content-sha256:" + payloadHash + "\nx-amz-date:" + amzDate + "\n";
        std::string signedHeaders = "host;x-amz-content-sha256;x-amz-date";
        std::string canonical = std::string(http::to_string(method)) + "\n" + uri + "\n\n" + canonicalHeaders + "\n" + signedHeaders + "\n" + payloadHash;
        std::string scope = std::string(dateStamp) + "/" + cfg_.region + "/s3/aws4_request";
        std::string toSign = std::string("AWS4-HMAC-SHA256\n") + amzDate + "\n" + scope + "\n" + crypto::sha256Hex(canonical);
        std::string k = crypto::hmacSha256Raw("AWS4" + cfg_.secretKey, dateStamp);
        k = crypto::hmacSha256Raw(k, cfg_.region);
        k = crypto::hmacSha256Raw(k, "s3");
        k = crypto::hmacSha256Raw(k, "aws4_request");
        std::string sig = crypto::hmacSha256Hex(k, toSign);

        http::request<http::string_body> req{method, uri, 11};
        req.set(http::field::host, hostHeader_);
        req.set("x-amz-date", amzDate);
        req.set("x-amz-content-sha256", payloadHash);
        req.set(http::field::authorization, "AWS4-HMAC-SHA256 Credential=" + cfg_.accessKey + "/" + scope +
                                                ", SignedHeaders=" + signedHeaders + ", Signature=" + sig);
        if (!ct.empty()) req.set(http::field::content_type, ct);
        req.body() = body;
        req.prepare_payload();

        asio::io_context io;
        tcp::resolver resolver(io);
        auto endpoints = resolver.resolve(host_, port_);
        http::response_parser<http::string_body> parser;
        parser.body_limit(64 * 1024 * 1024);
        if (method == http::verb::head) parser.skip(true);
        beast::flat_buffer buf;
        auto timeout = std::chrono::seconds(cfg_.timeoutSec);
        if (tls_) {
            beast::ssl_stream<beast::tcp_stream> s(io, *tls_);
            if (!SSL_set_tlsext_host_name(s.native_handle(), host_.c_str())) throw StorageError("SNI failed");
            s.set_verify_callback(ssl::host_name_verification(host_));
            beast::get_lowest_layer(s).expires_after(timeout);
            beast::get_lowest_layer(s).connect(endpoints);
            s.handshake(ssl::stream_base::client);
            http::write(s, req);
            http::read(s, buf, parser);
            beast::error_code ec;
            s.shutdown(ec);
        } else {
            beast::tcp_stream s(io);
            s.expires_after(timeout);
            s.connect(endpoints);
            http::write(s, req);
            http::read(s, buf, parser);
            beast::error_code ec;
            s.socket().shutdown(tcp::socket::shutdown_both, ec);
        }
        return parser.release();
    }

    StorageConfig cfg_;
    std::string scheme_, host_, port_, hostHeader_;
    std::unique_ptr<ssl::context> tls_;
};

class FsStorage : public Storage {
public:
    explicit FsStorage(StorageConfig c) : root_(c.path) {}
    std::string type() const override { return "filesystem"; }
    void init() override { fs::create_directories(root_); }
    void put(const std::string& key, const std::string& data, const std::string&) override {
        auto p = path(key);
        fs::create_directories(p.parent_path());
        auto tmp = p;
        tmp += ".tmp";
        {
            std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
            o.write(data.data(), static_cast<std::streamsize>(data.size()));
            if (!o) throw StorageError("write failed: " + tmp.string());
        }
        fs::rename(tmp, p); // atomic replace
    }
    std::optional<std::string> get(const std::string& key) override {
        std::ifstream in(path(key), std::ios::binary);
        if (!in) return std::nullopt;
        std::stringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }
    void remove(const std::string& key) override {
        std::error_code ec;
        fs::remove(path(key), ec);
    }
    bool health() override {
        std::error_code ec;
        return fs::is_directory(root_, ec);
    }
private:
    fs::path path(const std::string& key) const {
        if (key.find("..") != std::string::npos) throw StorageError("invalid key");
        return root_ / key;
    }
    fs::path root_;
};

} // namespace

std::unique_ptr<Storage> makeStorage(const StorageConfig& cfg) {
    if (cfg.type == "s3") return std::make_unique<S3Storage>(cfg);
    if (cfg.type == "filesystem") return std::make_unique<FsStorage>(cfg);
    throw StorageError("storage.type must be s3 or filesystem");
}

} // namespace vc::media
