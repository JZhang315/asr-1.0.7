#include "web/HttpServer.h"
#include "core/Logger.h"
#include "core/Stats.h"
#include "net/IoLoop.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <sstream>

namespace arena::web {

namespace {
constexpr size_t kMaxHead = 16 * 1024;
constexpr size_t kMaxPipelined = 2 * 1024 * 1024;   // bytes buffered while a request is being answered
constexpr size_t kChunk = 64 * 1024;
constexpr uint64_t kMaxDiscard = 64ull * 1024 * 1024;

std::string lower(std::string s) {
    for (auto& ch : s) ch = (char)std::tolower((unsigned char)ch);
    return s;
}
std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    return s.substr(a, b - a);
}
bool parseU64(const std::string& s, uint64_t& v) {
    if (s.empty() || s.size() > 18) return false;
    v = 0;
    for (char ch : s) { if (ch < '0' || ch > '9') return false; v = v * 10 + (uint64_t)(ch - '0'); }
    return true;
}
} // namespace

const char* httpStatusText(int s) {
    switch (s) {
        case 200: return "OK";
        case 201: return "Created";
        case 204: return "No Content";
        case 206: return "Partial Content";
        case 304: return "Not Modified";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 409: return "Conflict";
        case 411: return "Length Required";
        case 413: return "Payload Too Large";
        case 415: return "Unsupported Media Type";
        case 416: return "Range Not Satisfiable";
        case 429: return "Too Many Requests";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error";
        case 503: return "Service Unavailable";
        case 507: return "Insufficient Storage";
        default:  return "Status";
    }
}

bool percentDecode(const std::string& in, std::string& out, bool plusIsSpace) {
    out.clear();
    out.reserve(in.size());
    auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%') {
            if (i + 2 >= in.size()) return false;
            int hi = hex(in[i + 1]), lo = hex(in[i + 2]);
            if (hi < 0 || lo < 0) return false;
            char ch = (char)(hi * 16 + lo);
            if (ch == '\0') return false;
            out.push_back(ch);
            i += 2;
        } else {
            out.push_back(plusIsSpace && in[i] == '+' ? ' ' : in[i]);
        }
    }
    return true;
}

int parseRange(const std::string& h, uint64_t size, uint64_t& from, uint64_t& length) {
    if (h.rfind("bytes=", 0) != 0 || h.find(',') != std::string::npos) return 0;   // multi-range: answer with the whole file
    std::string spec = trim(h.substr(6));
    auto dash = spec.find('-');
    if (dash == std::string::npos) return 0;
    std::string a = trim(spec.substr(0, dash)), b = trim(spec.substr(dash + 1));
    uint64_t x = 0, y = 0;
    if (a.empty()) {                                   // last n bytes
        if (!parseU64(b, y)) return 0;
        if (y == 0 || size == 0) return -1;
        length = std::min(y, size);
        from = size - length;
        return 1;
    }
    if (!parseU64(a, x) || (!b.empty() && !parseU64(b, y))) return 0;
    if (!b.empty() && y < x) return 0;
    if (x >= size) return -1;
    uint64_t last = b.empty() ? size - 1 : std::min(y, size - 1);
    from = x;
    length = last - x + 1;
    return 1;
}

std::string HttpRequest::header(const std::string& n) const { auto it = headers.find(n); return it == headers.end() ? std::string() : it->second; }
std::string HttpRequest::param(const std::string& n, const std::string& def) const { auto it = query.find(n); return it == query.end() ? def : it->second; }
std::string HttpRequest::cookie(const std::string& name) const {
    std::istringstream ss(header("cookie"));
    std::string part;
    while (std::getline(ss, part, ';')) {
        part = trim(part);
        auto eq = part.find('=');
        if (eq != std::string::npos && part.compare(0, eq, name) == 0) return part.substr(eq + 1);
    }
    return {};
}

HttpReply HttpReply::text(int status, const std::string& s) {
    HttpReply r;
    r.status = status;
    r.contentType = "text/plain; charset=utf-8";
    r.body = s;
    return r;
}

// ---------------------------------------------------------------- connection

HttpServerConnection::~HttpServerConnection() { dropUpload(); }

void HttpServerConnection::onConnected(net::Connection& c) {
    conn_ = c.shared_from_this();
    c.setIdleTimeoutMs(kIdleMs);
}

void HttpServerConnection::onClosed(net::Connection&, const std::string&) {
    dropUpload();
    file_.close();
}

void HttpServerConnection::dropUpload() {
    if (state_ != State::Upload) return;
    state_ = State::Head;
    upload_.close();
    std::error_code ec;
    std::filesystem::remove(std::filesystem::path(req_.uploadPath), ec);
}

void HttpServerConnection::onData(net::Connection& c, std::vector<uint8_t>& in) {
    if (closing_) {
        discarded_ += in.size();
        in.clear();
        if (discarded_ > kMaxDiscard) c.abort("http: refused body too large to drain");
        return;
    }
    if (buf_.empty()) {
        buf_.swap(in);
    } else {
        const size_t old = buf_.size();
        buf_.resize(old + in.size());
        if (!in.empty()) std::memcpy(buf_.data() + old, in.data(), in.size());
        in.clear();
    }
    if ((state_ == State::Handling || state_ == State::Sending) && buf_.size() > kMaxPipelined) { c.abort("http: too much pipelined data"); return; }
    process(c);
}

void HttpServerConnection::process(net::Connection& c) {
    while (!closing_) {
        if (state_ == State::Head) {
            static const char kEnd[] = "\r\n\r\n";
            auto it = std::search(buf_.begin(), buf_.end(), kEnd, kEnd + 4);
            size_t headLen = (size_t)(it - buf_.begin());
            if (it == buf_.end() ? buf_.size() > kMaxHead : headLen > kMaxHead) { refuse(c, HttpReply::text(431, "request header too large")); return; }
            if (it == buf_.end()) return;
            if (!parseHead(c, headLen)) {                  // answered from the head alone
                if (state_ != State::Head) return;
                continue;
            }
        }
        if (state_ == State::Body) {
            size_t n = (size_t)std::min<uint64_t>(bodyLeft_, buf_.size());
            req_.body.append((const char*)buf_.data(), n);
            buf_.erase(buf_.begin(), buf_.begin() + (std::ptrdiff_t)n);
            bodyLeft_ -= n;
            if (bodyLeft_) return;
            dispatch(c);
        } else if (state_ == State::Upload) {
            size_t n = (size_t)std::min<uint64_t>(bodyLeft_, buf_.size());
            upload_.write((const char*)buf_.data(), (std::streamsize)n);
            uploadHash_->update(buf_.data(), n);
            buf_.erase(buf_.begin(), buf_.begin() + (std::ptrdiff_t)n);
            bodyLeft_ -= n;
            bool bad = !upload_;
            if (!bad && !bodyLeft_) { upload_.close(); bad = upload_.fail(); }
            if (bad) {
                LOG_ERROR() << "portal: writing upload " << req_.uploadPath << " failed (disk full?)";
                dropUpload();
                refuse(c, HttpReply::text(507, "the server could not store the file"));
                return;
            }
            if (bodyLeft_) return;
            req_.uploadSha256 = uploadHash_->finishHex();
            uploadHash_.reset();
            dispatch(c);
        }
        if (state_ != State::Head) return;                 // waiting for the application or the socket
    }
}

bool HttpServerConnection::parseHead(net::Connection& c, size_t headLen) {
    std::string head((const char*)buf_.data(), headLen);
    buf_.erase(buf_.begin(), buf_.begin() + (std::ptrdiff_t)headLen + 4);
    Stats::instance().httpRequests.fetch_add(1);
    c.noteActivity();

    req_ = HttpRequest{};
    keepAlive_ = true;
    method_.clear(); range_.clear(); ifNoneMatch_.clear();
    auto bad = [&](const char* why) { refuse(c, HttpReply::text(400, why)); return false; };

    std::istringstream ss(head);
    std::string line;
    if (!std::getline(ss, line)) return bad("bad request");
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::string target, version;
    { std::istringstream ls(line); ls >> req_.method >> target >> version; }
    if (req_.method.empty() || target.empty() || target[0] != '/' || version.rfind("HTTP/1.", 0) != 0) return bad("bad request line");
    method_ = req_.method;

    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto colon = line.find(':');
        if (colon == std::string::npos || colon == 0 || line[0] == ' ' || line[0] == '\t') return bad("bad header line");
        std::string name = lower(line.substr(0, colon)), value = trim(line.substr(colon + 1));
        if (name.find(' ') != std::string::npos) return bad("bad header name");
        auto ins = req_.headers.emplace(name, value);
        if (!ins.second) {
            if (name == "content-length" || name == "host") return bad("duplicate header");   // request smuggling guard
            ins.first->second += (name == "cookie" ? "; " : ", ") + value;
        }
    }

    std::string rawPath = target, rawQuery;
    auto q = target.find('?');
    if (q != std::string::npos) { rawPath = target.substr(0, q); rawQuery = target.substr(q + 1); }
    if (!percentDecode(rawPath, req_.path, false)) return bad("bad path encoding");
    std::istringstream qs(rawQuery);
    std::string kv;
    while (std::getline(qs, kv, '&')) {
        if (kv.empty()) continue;
        auto eq = kv.find('=');
        std::string k, v;
        if (!percentDecode(kv.substr(0, eq), k, true) || (eq != std::string::npos && !percentDecode(kv.substr(eq + 1), v, true))) return bad("bad query encoding");
        req_.query[k] = v;
    }
    std::string conn = lower(req_.header("connection"));
    keepAlive_ = version == "HTTP/1.0" ? conn == "keep-alive" : conn.find("close") == std::string::npos;
    range_ = req_.header("range");
    ifNoneMatch_ = req_.header("if-none-match");
    req_.tls = c.isTls();
    req_.peerIp = c.peer().substr(0, c.peer().rfind(':'));

    if (req_.headers.count("transfer-encoding")) { refuse(c, HttpReply::text(411, "chunked request bodies are not supported, send Content-Length")); return false; }
    uint64_t len = 0;
    if (req_.headers.count("content-length") && !parseU64(req_.header("content-length"), len)) return bad("bad Content-Length");

    BodyPolicy policy = app_.admit(req_);
    if (policy.reject || len > policy.maxBody) {
        HttpReply r = policy.reject ? std::move(policy.reply) : HttpReply::text(413, "request body too large");
        if (len == 0) reply(c, std::move(r)); else refuse(c, std::move(r));
        return false;
    }
    if (lower(req_.header("expect")) == "100-continue" && len) {
        static const std::string k100 = "HTTP/1.1 100 Continue\r\n\r\n";
        c.send((const uint8_t*)k100.data(), k100.size());
    }
    bodyLeft_ = len;
    if (!policy.uploadTo.empty()) {
        req_.uploadPath = policy.uploadTo;
        req_.uploadSize = len;
        state_ = State::Upload;
        uploadHash_ = std::make_unique<Sha256Stream>();
        upload_.clear();
        upload_.open(std::filesystem::path(req_.uploadPath), std::ios::binary | std::ios::trunc);
    } else {
        state_ = State::Body;
        req_.body.reserve((size_t)std::min<uint64_t>(len, 1 << 20));
    }
    return true;
}

void HttpServerConnection::dispatch(net::Connection& c) {
    state_ = State::Handling;
    std::weak_ptr<HttpServerConnection> weakSelf = shared_from_this();
    std::weak_ptr<net::Connection> weakConn = c.shared_from_this();
    app_.handle(std::move(req_), [weakSelf, weakConn](HttpReply r) {
        auto conn = weakConn.lock();                        // keeps the loop reachable: a live connection is owned by it
        if (!conn || conn->isClosed()) return;
        auto shared = std::make_shared<HttpReply>(std::move(r));
        conn->loop().post([weakSelf, conn, shared] {
            auto self = weakSelf.lock();
            if (!self || conn->isClosed()) return;
            self->reply(*conn, std::move(*shared));
            self->process(*conn);                           // next pipelined request, if any
        });
    });
    req_ = HttpRequest{};
}

// The client may still be sending the body we do not want. Closing right away would reset the
// connection and could destroy the answer before the client reads it, so keep reading (and
// discarding) until the client closes or falls silent.
void HttpServerConnection::refuse(net::Connection& c, HttpReply r) {
    keepAlive_ = false;
    linger_ = true;
    reply(c, std::move(r));
}

void HttpServerConnection::reply(net::Connection& c, HttpReply r) {
    const bool head = method_ == "HEAD";
    fileLeft_ = 0;
    uint64_t length = r.body.size();
    std::string rangeHeader;

    if (!r.etag.empty() && r.status == 200 && !ifNoneMatch_.empty() && ifNoneMatch_.find(r.etag) != std::string::npos) {
        r.status = 304; r.body.clear(); r.filePath.clear(); length = 0;
    }
    if (!r.filePath.empty()) {
        std::error_code ec;
        auto p = std::filesystem::path(r.filePath);
        uint64_t size = std::filesystem::file_size(p, ec);
        file_.close();
        file_.clear();
        if (!ec) file_.open(p, std::ios::binary);
        if (ec || !file_) {
            LOG_ERROR() << "portal: cannot read " << r.filePath;
            r = HttpReply::text(404, "file not found");
            length = r.body.size();
        } else {
            uint64_t from = 0, n = size;
            int rc = r.status == 200 && !range_.empty() ? parseRange(range_, size, from, n) : 0;
            if (rc < 0) {
                r = HttpReply::text(416, "range not satisfiable");
                r.headers.emplace_back("Content-Range", "bytes */" + std::to_string(size));
                length = r.body.size();
                file_.close();
            } else {
                if (rc > 0) {
                    r.status = 206;
                    rangeHeader = "bytes " + std::to_string(from) + "-" + std::to_string(from + n - 1) + "/" + std::to_string(size);
                    file_.seekg((std::streamoff)from);
                }
                r.body.clear();
                length = n;
                fileLeft_ = head ? 0 : n;
            }
        }
    }

    std::ostringstream o;
    o << "HTTP/1.1 " << r.status << ' ' << httpStatusText(r.status) << "\r\n";
    if (r.status != 304 && r.status != 204) o << "Content-Type: " << r.contentType << "\r\nContent-Length: " << length << "\r\n";
    o << "Cache-Control: " << r.cacheControl << "\r\nX-Content-Type-Options: nosniff\r\n";
    if (!r.etag.empty()) o << "ETag: " << r.etag << "\r\n";
    if (!r.filePath.empty()) o << "Accept-Ranges: bytes\r\n";
    if (!rangeHeader.empty()) o << "Content-Range: " << rangeHeader << "\r\n";
    for (const auto& h : r.headers) {
        if (h.second.find_first_of("\r\n") != std::string::npos) continue;   // never let data split the header block
        o << h.first << ": " << h.second << "\r\n";
    }
    o << "Connection: " << (keepAlive_ ? "keep-alive" : "close") << "\r\n\r\n";
    if (!head) o << r.body;
    std::string s = o.str();
    c.noteActivity();
    c.send((const uint8_t*)s.data(), s.size());
    if (fileLeft_) { state_ = State::Sending; return; }      // onDrained() streams the file
    file_.close();
    finished(c);
}

void HttpServerConnection::onDrained(net::Connection& c) {
    c.noteActivity();
    if (state_ != State::Sending) return;
    pump(c);
    if (state_ == State::Head && !closing_) process(c);
}

void HttpServerConnection::pump(net::Connection& c) {
    std::vector<uint8_t> chunk((size_t)std::min<uint64_t>(kChunk, fileLeft_));
    file_.read((char*)chunk.data(), (std::streamsize)chunk.size());
    if ((size_t)file_.gcount() != chunk.size()) {             // truncated under us: the length header is already out
        c.abort("http: file changed while sending");
        return;
    }
    fileLeft_ -= chunk.size();
    c.send(std::move(chunk));
    if (!fileLeft_) { file_.close(); finished(c); }
}

void HttpServerConnection::finished(net::Connection& c) {
    state_ = State::Head;
    if (keepAlive_) return;
    closing_ = true;
    if (linger_) { buf_.clear(); c.setIdleTimeoutMs(1500); }
    else c.close("http: done");
}

} // namespace arena::web
