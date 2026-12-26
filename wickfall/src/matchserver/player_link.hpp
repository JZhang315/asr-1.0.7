#pragma once
#include <memory>
#include <string>
#include <utility>

#include "net/line_conn.hpp"

namespace wf {

// How a match worker talks to a connection that lives on the network thread.
// Messages are serialized on the worker and collected; flush() hands them over
// together, so that the answer to one request costs one wake-up and one write.
// Used from the match's strand only.
class PlayerLink {
 public:
  PlayerLink(asio::io_context& network, std::weak_ptr<LineConn> conn) : network_(network), conn_(std::move(conn)) {}

  void send(const json::object& message) { sendLine(LineConn::toLine(message)); }
  void sendLine(std::string&& line) {
    if (collected_.empty())
      collected_ = std::move(line);
    else
      collected_ += line;
  }
  void flush() {
    if (collected_.empty()) return;
    asio::post(network_, [conn = conn_, lines = std::exchange(collected_, {})]() mutable {
      if (const auto c = conn.lock()) c->sendLine(std::move(lines));
    });
  }
  void closeAfterFlush() {
    flush();
    asio::post(network_, [conn = conn_] {
      if (const auto c = conn.lock()) c->closeAfterFlush();
    });
  }

 private:
  asio::io_context& network_;
  std::string collected_;
  std::weak_ptr<LineConn> conn_;  // an open connection keeps itself alive
};

}  // namespace wf
