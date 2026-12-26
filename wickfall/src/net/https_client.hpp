#pragma once
#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <functional>
#include <string>

namespace wf {

// Minimal asynchronous HTTPS GET, for calling web APIs from a service's network
// thread. Certificates and host names are always verified against the system's
// trusted authorities (or SSL_CERT_FILE, if set).
class HttpsClient {
 public:
  struct Response {
    int status = 0;  // 0 if there was no answer; `body` then says why
    std::string body;
  };
  using Done = std::function<void(Response)>;

  HttpsClient(boost::asio::io_context& io, std::string host, std::string port);
  void get(const std::string& target, Done done);  // done is called exactly once, later

 private:
  boost::asio::io_context& io_;
  std::string host_;
  std::string port_;
  boost::asio::ssl::context tls_;
};

}  // namespace wf
