#pragma once
#include <functional>
#include <map>
#include <string>
#include <string_view>

#include "net/line_conn.hpp"

namespace wf {

struct HttpRequest {
  std::string path;                          // without the query
  std::map<std::string, std::string> query;  // plain letters, digits and .-_ only; anything else is left out
  std::string authorization;                 // the header, or empty
  bool isPost = false;
  std::string body;  // with POST only, 8 KB at most
};
struct HttpResponse {
  int status = 200;
  std::string type = "text/plain; charset=utf-8";
  std::string body;
  std::string location{};  // with status 302: where to look instead
  bool cacheable = false;  // forever: the address changes with the contents
  milliseconds delay{0};   // before answering, to slow down whoever is guessing
};

// A small web server for a page and its data. It knows GET, HEAD and POST; the handler has to
// refuse POST where it is not expected. Runs on the thread of its io_context, so handlers must be quick.
class HttpServer {
 public:
  using Handler = std::function<HttpResponse(const HttpRequest&)>;
  HttpServer(asio::io_context& io, const std::string& address, unsigned short port, Handler handler);
  unsigned short port() const { return listener_.port(); }

 private:
  Handler handler_;
  std::shared_ptr<int> open_ = std::make_shared<int>(0);  // connections
  Listener listener_;
};

}  // namespace wf
