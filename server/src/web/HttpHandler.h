// HttpHandler.h - minimal HTTP/1.1 GET server for the dashboard. One request
// per connection ("Connection: close"); good enough for an admin page.
#pragma once

#include "net/Connection.h"

#include <functional>
#include <memory>
#include <string>

namespace arena::web {

struct HttpResponse {
    int status = 200;
    std::string contentType = "text/plain; charset=utf-8";
    std::string body;
};

// Route function: (method, path, query) -> response
using HttpRouter = std::function<HttpResponse(const std::string& method, const std::string& path, const std::string& query)>;

class HttpHandler : public net::ConnectionHandler {
public:
    explicit HttpHandler(HttpRouter router) : router_(std::move(router)) {}
    void onConnected(net::Connection& c) override;
    void onData(net::Connection& c, std::vector<uint8_t>& in) override;

private:
    HttpRouter router_;
    bool responded_ = false;
};

} // namespace arena::web
