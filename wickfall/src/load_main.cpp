// Load generator: full matches of eight connected players each, who behave roughly
// like people (a handful of requests per preparation phase, never "ready").
// Usage: wickfall_load <coordinator port> <region> <matches> <preparation ms> [encrypted]
// Encrypted, it takes any certificate: this is about the work, not about trust.
#include <algorithm>
#include <atomic>
#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/json.hpp>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "net/messages.hpp"

namespace asio = boost::asio;
namespace wire = wf::wire;
namespace json = boost::json;
using asio::ip::tcp;
using asio::use_awaitable;
using Clock = std::chrono::steady_clock;
template <class T = void>
using Task = asio::awaitable<T>;

namespace {

bool is(const json::object& m, std::string_view name) { return std::string_view(m.at("msg").as_string()) == name; }

constexpr int kRequestsPerRound = 8;
std::atomic<long> gRequests{0}, gBytes{0}, gFinished{0}, gFailed{0};
bool gEncrypted = false;
asio::ssl::context gTls(asio::ssl::context::tls_client);
std::mutex gMutex;
std::vector<float> gLatencies;  // ms

class Peer {
 public:
  explicit Peer(asio::any_io_executor ex) : stream_(ex, gTls) {}
  Task<> connect(unsigned short port) {
    co_await stream_.next_layer().async_connect({asio::ip::address_v4::loopback(), port}, use_awaitable);
    stream_.next_layer().set_option(tcp::no_delay(true));
    if (gEncrypted) co_await stream_.async_handshake(asio::ssl::stream_base::client, use_awaitable);
  }
  Task<> send(json::object m) {
    const std::string line = json::serialize(m) + '\n';
    if (gEncrypted) co_await asio::async_write(stream_, asio::buffer(line), use_awaitable);
    else co_await asio::async_write(stream_.next_layer(), asio::buffer(line), use_awaitable);
  }
  Task<json::object> read() {
    const std::size_t n = gEncrypted ? co_await asio::async_read_until(stream_, asio::dynamic_buffer(buffer_), '\n', use_awaitable)
                                     : co_await asio::async_read_until(stream_.next_layer(), asio::dynamic_buffer(buffer_), '\n', use_awaitable);
    gBytes += static_cast<long>(n);
    json::object m = json::parse(std::string_view(buffer_).substr(0, n - 1)).as_object();
    buffer_.erase(0, n);
    co_return m;
  }
  // Ask, and pass over everything else until the answer; objects are handed to `seen`.
  template <class F>
  Task<json::object> ask(json::object m, F seen) {
    m["id"] = 1;
    co_await send(std::move(m));
    for (;;) {
      json::object r = co_await read();
      if (is(r, wire::Error)) throw std::runtime_error(json::serialize(r));
      if (is(r, wire::Ok)) co_return r;
      seen(r);
    }
  }

 private:
  asio::ssl::stream<tcp::socket> stream_;
  std::string buffer_;
};

struct Player {
  explicit Player(asio::any_io_executor ex) : peer(ex), pause(ex) {}
  Peer peer;
  asio::steady_timer pause;
  std::unordered_map<std::int64_t, Clock::time_point> waiting;
  std::vector<float> latencies;
  std::int64_t lastId = 1;
};

// Runs beside play(), on the same strand.
Task<> actRound(std::shared_ptr<Player> p, int round, int prepMs) {
  for (int i = 0; i < kRequestsPerRound; ++i) {
    p->pause.expires_after(std::chrono::milliseconds(prepMs / (kRequestsPerRound + 2)));
    co_await p->pause.async_wait(use_awaitable);
    json::object m = i == 3 ? json::object{{"msg", wire::RerollShop}}
                     : i == 7 ? json::object{{"msg", wire::UpgradeLevel}}
                              : json::object{{"msg", wire::BuyHero}, {"slot", (i + round) % 5}};
    m["id"] = ++p->lastId;
    p->waiting[p->lastId] = Clock::now();
    ++gRequests;
    co_await p->peer.send(std::move(m));
  }
}

Task<> play(unsigned short port, std::string ticket, int prepMs) {
  const auto ex = co_await asio::this_coro::executor;
  auto p = std::make_shared<Player>(ex);
  try {
    co_await p->peer.connect(port);
    co_await p->peer.send({{"msg", wire::JoinMatch}, {"version", wire::kProtocolVersion}, {"ticket", ticket}, {"id", 1}});
    for (std::int64_t acted = 0;;) {
      const json::object m = co_await p->peer.read();
      const std::string_view type = m.at("msg").as_string();
      if (type == wire::MatchResult) break;
      if (const auto* id = m.if_contains("id"))
        if (const auto it = p->waiting.find(id->as_int64()); it != p->waiting.end()) {
          p->latencies.push_back(std::chrono::duration<float, std::milli>(Clock::now() - it->second).count());
          p->waiting.erase(it);
        }
      if (type != wire::MatchState || m.at("phase") != "preparation" || m.at("round").as_int64() == acted) continue;
      if (m.at("players").at(static_cast<std::size_t>(m.at("seat").as_int64())).at("place").as_int64() != 0) {
        co_await p->peer.send({{"msg", wire::Ping}});  // out, but still there: the server hangs up on those who say nothing
        continue;
      }
      acted = m.at("round").as_int64();
      asio::co_spawn(ex, actRound(p, static_cast<int>(acted), prepMs), asio::detached);
    }
    ++gFinished;
  } catch (const std::exception& e) {
    if (gFailed++ == 0) std::fprintf(stderr, "player failed: %s\n", e.what());
  }
  const std::lock_guard lock(gMutex);
  gLatencies.insert(gLatencies.end(), p->latencies.begin(), p->latencies.end());
}

// Log eight players in, put them in a lobby, and send them off to their match.
Task<> match(asio::thread_pool& pool, unsigned short port, std::string region, int number, int prepMs) {
  const auto ex = co_await asio::this_coro::executor;
  try {
    std::vector<std::unique_ptr<Peer>> peers;
    std::string code;
    const auto ignore = [](const json::object&) {};
    for (int i = 0; i < 8; ++i) {
      peers.push_back(std::make_unique<Peer>(ex));
      Peer& peer = *peers.back();
      co_await peer.connect(port);
      co_await peer.ask({{"msg", wire::LoginRequest}, {"version", wire::kProtocolVersion}, {"name", "L" + std::to_string(number) + "-" + std::to_string(i)}}, ignore);
      if (i == 0)
        co_await peer.ask({{"msg", wire::CreateLobby}, {"region", region}}, [&](const json::object& m) {
          if (is(m, wire::SharedObjectChanged) && m.at("type") == "lobby") code = m.at("data").at("code").as_string();
        });
      else
        co_await peer.ask({{"msg", wire::JoinLobby}, {"code", code}}, ignore);
    }
    co_await peers[0]->send({{"msg", wire::StartLobby}});
    for (auto& peer : peers)
      for (;;) {
        const json::object m = co_await peer->read();
        if (!is(m, wire::ServerConnectionInfo)) continue;
        asio::co_spawn(asio::make_strand(pool),
                       play(static_cast<unsigned short>(m.at("port").as_int64()), std::string(m.at("ticket").as_string()), prepMs),
                       asio::detached);
        break;
      }
  } catch (const std::exception& e) {
    if ((gFailed += 8) == 8) std::fprintf(stderr, "match setup failed: %s\n", e.what());
  }
}

}  // namespace

int main(int argc, char** argv) {
  gEncrypted = argc == 6 && std::string_view(argv[5]) == "encrypted";
  if (argc != 5 && !gEncrypted) {
    std::fprintf(stderr, "usage: %s <coordinator port> <region> <matches> <preparation ms> [encrypted]\n", argv[0]);
    return 2;
  }
  const auto port = static_cast<unsigned short>(std::atoi(argv[1]));
  const int matches = std::atoi(argv[3]);
  const int prepMs = std::atoi(argv[4]);
  asio::thread_pool pool(std::max(2u, std::thread::hardware_concurrency()));
  for (int i = 0; i < matches; ++i)
    asio::co_spawn(asio::make_strand(pool), match(pool, port, argv[2], i, prepMs), asio::detached);
  pool.join();

  std::sort(gLatencies.begin(), gLatencies.end());
  const auto at = [](double q) {
    return gLatencies.empty() ? 0.f : gLatencies[static_cast<std::size_t>(q * static_cast<double>(gLatencies.size() - 1))];
  };
  std::printf("%ld players finished, %ld failed\n", gFinished.load(), gFailed.load());
  std::printf("%ld requests, answered in %.2f ms (median), %.2f ms (99%%), %.1f ms (worst)\n", gRequests.load(), at(0.5),
              at(0.99), at(1));
  std::printf("%.0f KB sent to each player\n", double(gBytes) / 1024 / std::max(1L, gFinished.load()));
  return gFailed == 0 ? 0 : 1;
}
