#pragma once
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "net/http_server.hpp"
#include "net/util.hpp"

namespace wf {

// The web page for whoever runs the servers, and the data behind it. Everything but the page
// itself needs a key: one is for looking only, the other also for doing something. Keeps a history in memory: every few
// seconds for an hour, every minute for a day.
class Monitor {
 public:
  struct Config {
    std::string bind = "127.0.0.1";
    unsigned short port = 7080;
    std::string key;       // for looking; empty: nobody can
    std::string adminKey;  // for acting as well; likewise
    std::string files;  // folder with the built page
  };

  // How things stood at one moment.
  struct ServerSample {
    std::string node;
    std::string region;
    int matches = 0;
    int capacity = 0;
    int players = 0;
    double network = 0;  // share of its one thread
    double workers = 0;  // share of all of them
    double memoryMb = 0;
    double requests = 0;  // per second
    double waitMs = 0;    // the worst since the last sample
  };
  struct Sample {
    std::int64_t at = 0;  // unix milliseconds
    int online = 0;
    std::map<std::string, int> queued;  // players, by region
    std::vector<ServerSample> servers;
  };
  struct Hooks {
    std::function<json::object()> status;
    std::function<Sample()> sample;
    std::function<std::string()> metrics;                      // in the text format of Prometheus
    std::function<json::object()> desk;                        // what only operators see
    std::function<json::object(const json::object& order)> act;  // has "error" if it was not done
  };

  Monitor(asio::io_context& io, Config config, Hooks hooks);
  unsigned short port() const { return http_.port(); }

  // Something worth telling. Kept for a while. What repeats itself is kept once, with a count.
  void note(std::string_view text, Level level);
  json::array events() const;  // newest first

  // Averages over `seconds` in at most 180 steps, but the worst value for waiting and load, and the
  // latest for capacity; null where nothing is known. For one region or one server, if given.
  json::object history(int seconds, const std::string& region, const std::string& node, std::int64_t now) const;
  void keep(Sample sample);  // public for tests

 private:
  HttpResponse answer(const HttpRequest& request);
  void loadFiles();
  void tick();

  Config config_;
  Hooks hooks_;
  struct Event {
    std::int64_t at;
    Level level;
    std::string text;
    int times = 1;
  };
  std::deque<Event> events_;
  std::deque<Sample> fine_;    // oldest first
  std::deque<Sample> coarse_;
  std::map<std::string, HttpResponse> files_;  // by path
  asio::steady_timer timer_;
  HttpServer http_;
};

std::int64_t unixMs();

}  // namespace wf
