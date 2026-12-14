#include "web/HttpHandler.h"
#include "core/Stats.h"

#include <cstring>
#include <sstream>

namespace arena::web {

void HttpHandler::onConnected(net::Connection& c) {
    c.setIdleTimeoutMs(10000);
}

static const char* statusText(int s) {
    switch (s) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 413: return "Payload Too Large";
        default:  return "Error";
    }
}

void HttpHandler::onData(net::Connection& c, std::vector<uint8_t>& in) {
    if (responded_) { in.clear(); return; }
    if (in.size() > 16 * 1024) {
        HttpResponse r; r.status = 413; r.body = "request too large";
        std::string head = "HTTP/1.1 413 Payload Too Large\r\nContent-Length: 17\r\nConnection: close\r\n\r\nrequest too large";
        c.send((const uint8_t*)head.data(), head.size());
        c.close("http: too large");
        responded_ = true;
        return;
    }
    // Wait for the end of headers.
    const char* begin = (const char*)in.data();
    const char* end = begin + in.size();
    const char* hdrEnd = nullptr;
    for (const char* p = begin; p + 3 < end; ++p) {
        if (p[0] == '\r' && p[1] == '\n' && p[2] == '\r' && p[3] == '\n') { hdrEnd = p; break; }
    }
    if (!hdrEnd) return;

    std::string request(begin, hdrEnd);
    in.clear();
    responded_ = true;
    Stats::instance().httpRequests.fetch_add(1);

    std::istringstream ss(request);
    std::string method, target, version;
    ss >> method >> target >> version;

    HttpResponse resp;
    if (method.empty() || target.empty()) {
        resp.status = 400; resp.body = "bad request";
    } else if (method != "GET" && method != "HEAD") {
        resp.status = 405; resp.body = "method not allowed";
    } else {
        std::string path = target, query;
        auto q = target.find('?');
        if (q != std::string::npos) { path = target.substr(0, q); query = target.substr(q + 1); }
        resp = router_(method, path, query);
    }

    std::ostringstream out;
    out << "HTTP/1.1 " << resp.status << ' ' << statusText(resp.status) << "\r\n"
        << "Content-Type: " << resp.contentType << "\r\n"
        << "Content-Length: " << resp.body.size() << "\r\n"
        << "Cache-Control: no-store\r\n"
        << "Access-Control-Allow-Origin: *\r\n"
        << "Connection: close\r\n\r\n";
    if (method != "HEAD") out << resp.body;
    std::string s = out.str();
    c.send((const uint8_t*)s.data(), s.size());
    c.close("http: done");
}

} // namespace arena::web
