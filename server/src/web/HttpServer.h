// HttpServer.h - HTTP/1.1 for the player portal: keep-alive, request bodies,
// uploads streamed to disk, and file responses streamed with back-pressure and
// byte ranges. (The monitoring dashboard keeps using the simpler HttpHandler.)
//
// Threading: parsing, body collection and file streaming run on the connection's
// IoLoop thread. HttpApp::handle() is called there too and must not block: it
// hands the work to another executor and calls `done` from any thread.
#pragma once

#include "core/Sha256.h"
#include "net/Connection.h"

#include <cstdint>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace arena::web {

struct HttpRequest {
    std::string method;                          // upper case
    std::string path;                            // percent-decoded, always starts with '/'
    std::map<std::string, std::string> query;    // percent-decoded
    std::map<std::string, std::string> headers;  // lower-case names
    std::string body;                            // empty when the body was streamed to a file
    std::string uploadPath;                      // finished upload (owned by the app from then on)
    uint64_t uploadSize = 0;
    std::string uploadSha256;
    std::string peerIp;
    bool tls = false;

    std::string header(const std::string& lowerName) const;
    std::string param(const std::string& name, const std::string& def = "") const;
    std::string cookie(const std::string& name) const;
};

struct HttpReply {
    int status = 200;
    std::string contentType = "application/json; charset=utf-8";
    std::string body;
    std::string filePath;                        // when set the file is streamed instead of `body`
    std::string etag;                            // quoted; enables If-None-Match
    std::string cacheControl = "no-store";
    std::vector<std::pair<std::string, std::string>> headers;

    static HttpReply text(int status, const std::string& s);
};

// What to do with the body of a request, decided from its head alone.
struct BodyPolicy {
    size_t maxBody = 64 * 1024;
    std::string uploadTo;                        // non-empty: stream the body into this file
    bool reject = false;                         // answer `reply` without reading the body
    HttpReply reply;
};

class HttpApp {
public:
    using Done = std::function<void(HttpReply)>;
    virtual ~HttpApp() = default;
    // Loop thread, must be quick: authorises uploads before a single byte is stored.
    virtual BodyPolicy admit(const HttpRequest& head) = 0;
    virtual void handle(HttpRequest req, Done done) = 0;
};

class HttpServerConnection : public net::ConnectionHandler, public std::enable_shared_from_this<HttpServerConnection> {
public:
    explicit HttpServerConnection(HttpApp& app) : app_(app) {}
    ~HttpServerConnection() override;

    void onConnected(net::Connection& c) override;
    void onData(net::Connection& c, std::vector<uint8_t>& in) override;
    void onDrained(net::Connection& c) override;
    void onClosed(net::Connection& c, const std::string& reason) override;

    static constexpr int kIdleMs = 60000;

private:
    enum class State { Head, Body, Upload, Handling, Sending };

    void process(net::Connection& c);
    bool parseHead(net::Connection& c, size_t headLen);
    void dispatch(net::Connection& c);
    void reply(net::Connection& c, HttpReply r);          // loop thread
    void refuse(net::Connection& c, HttpReply r);         // reply, then close (the request body is not read)
    void pump(net::Connection& c);                        // next chunk of the file being sent
    void finished(net::Connection& c);
    void dropUpload();

    HttpApp& app_;
    std::weak_ptr<net::Connection> conn_;
    State state_ = State::Head;
    std::vector<uint8_t> buf_;
    bool keepAlive_ = true;
    bool closing_ = false;
    bool linger_ = false;                                  // closing, but still draining a refused body
    uint64_t discarded_ = 0;

    HttpRequest req_;
    std::string method_, range_, ifNoneMatch_;             // of the request being answered
    uint64_t bodyLeft_ = 0;
    std::ofstream upload_;
    std::unique_ptr<Sha256Stream> uploadHash_;

    std::ifstream file_;
    uint64_t fileLeft_ = 0;
};

// Exposed for tests.
bool percentDecode(const std::string& in, std::string& out, bool plusIsSpace);
// "bytes=a-b", "bytes=a-", "bytes=-n" for a resource of `size` bytes.
// 0 = no (usable) range: send everything, 1 = range in from/length, -1 = unsatisfiable (416).
int parseRange(const std::string& header, uint64_t size, uint64_t& from, uint64_t& length);
const char* httpStatusText(int status);

} // namespace arena::web
