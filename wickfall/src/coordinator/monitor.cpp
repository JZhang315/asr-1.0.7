#include "coordinator/monitor.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace wf {
namespace {

constexpr milliseconds kEvery{5000};
constexpr std::int64_t kFineMs = 3600 * 1000;
constexpr std::int64_t kCoarseEveryMs = 60 * 1000;
constexpr std::int64_t kCoarseMs = 24 * 3600 * 1000;
constexpr int kSteps = 180;
constexpr std::size_t kEvents = 200;
constexpr std::ptrdiff_t kLookBack = 20;
constexpr std::uintmax_t kLargestFile = 4 << 20;
constexpr milliseconds kWrongKeyDelay{1000};

std::string_view levelName(Level level) { return level == Level::Info ? "info" : level == Level::Warning ? "warning" : "error"; }

std::string typeOf(const std::filesystem::path& file) {
  static const std::map<std::string, std::string> kTypes{{".html", "text/html; charset=utf-8"},
                                                         {".js", "text/javascript; charset=utf-8"},
                                                         {".css", "text/css; charset=utf-8"},
                                                         {".svg", "image/svg+xml"},
                                                         {".json", "application/json"},
                                                         {".woff2", "font/woff2"}};
  const auto it = kTypes.find(file.extension().string());
  return it == kTypes.end() ? "application/octet-stream" : it->second;
}

HttpResponse jsonResponse(int status, const json::object& body, milliseconds delay = milliseconds(0)) {
  return {.status = status, .type = "application/json", .body = json::serialize(body), .cacheable = false, .delay = delay};
}

// Collects what falls into one step of a chart.
struct Bucket {
  int samples = 0;
  double online = 0, queued = 0, matches = 0, capacity = 0, players = 0, memory = 0, requests = 0;
  double network = 0, workers = 0, wait = 0;
};

double tidy(double v) { return std::round(v * 1000) / 1000; }

}  // namespace

std::int64_t unixMs() {
  return std::chrono::duration_cast<milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

Monitor::Monitor(asio::io_context& io, Config config, Hooks hooks)
    : config_(std::move(config)),
      hooks_(std::move(hooks)),
      timer_(io),
      http_(io, config_.bind, config_.port, [this](const HttpRequest& request) { return answer(request); }) {
  if (config_.key.empty() && config_.adminKey.empty()) throw std::invalid_argument("the monitor needs a key");
  if (config_.key == config_.adminKey) throw std::invalid_argument("the keys for looking and for acting must differ");
  loadFiles();
  timer_.expires_after(milliseconds(1000));  // the first look is soon, so that the page is not empty for long
  timer_.async_wait([this](boost::system::error_code ec) {
    if (!ec) tick();
  });
}

void Monitor::tick() {
  keep(hooks_.sample());
  timer_.expires_after(kEvery);
  timer_.async_wait([this](boost::system::error_code ec) {
    if (!ec) tick();
  });
}

void Monitor::keep(Sample sample) {
  if (coarse_.empty() || sample.at - coarse_.back().at >= kCoarseEveryMs) {
    coarse_.push_back(sample);
    // The worst moments of the minute before must not get lost.
    for (auto it = fine_.rbegin(); it != fine_.rend() && sample.at - it->at < kCoarseEveryMs; ++it)
      for (const ServerSample& past : it->servers)
        for (ServerSample& s : coarse_.back().servers)
          if (s.node == past.node) {
            s.waitMs = std::max(s.waitMs, past.waitMs);
            s.network = std::max(s.network, past.network);
            s.workers = std::max(s.workers, past.workers);
          }
  }
  fine_.push_back(std::move(sample));
  while (fine_.front().at <= fine_.back().at - kFineMs) fine_.pop_front();
  while (coarse_.front().at <= coarse_.back().at - kCoarseMs) coarse_.pop_front();
}

void Monitor::note(std::string_view text, Level level) {
  Event event{unixMs(), level, std::string(text)};
  const auto recent = std::ssize(events_) > kLookBack ? events_.end() - kLookBack : events_.begin();
  if (const auto same = std::find_if(recent, events_.end(), [&](const Event& e) { return e.text == text; }); same != events_.end()) {
    event.times += same->times;
    events_.erase(same);
  }
  events_.push_back(std::move(event));
  if (events_.size() > kEvents) events_.pop_front();
}

json::array Monitor::events() const {
  json::array out;
  for (auto e = events_.rbegin(); e != events_.rend(); ++e)
    out.push_back(json::object{{"at", e->at}, {"level", levelName(e->level)}, {"text", e->text}, {"times", e->times}});
  return out;
}

json::object Monitor::history(int seconds, const std::string& region, const std::string& node, std::int64_t now) const {
  const std::int64_t span = static_cast<std::int64_t>(seconds) * 1000;
  const bool fine = span <= kFineMs;
  const std::int64_t every = fine ? kEvery.count() : kCoarseEveryMs;
  const std::int64_t step = std::max(every, span / kSteps);
  const std::int64_t end = now / step * step + step, start = end - span / step * step;
  std::vector<Bucket> buckets(static_cast<std::size_t>((end - start) / step));

  for (const Sample& sample : fine ? fine_ : coarse_) {
    if (sample.at < start || sample.at >= end) continue;
    Bucket& b = buckets[static_cast<std::size_t>((sample.at - start) / step)];
    ++b.samples;
    b.online += sample.online;
    b.capacity = 0;  // the latest: an average would be a number of places that there never were
    if (node.empty())
      for (const auto& [where, players] : sample.queued)
        if (region.empty() || where == region) b.queued += players;
    for (const ServerSample& s : sample.servers) {
      if ((!region.empty() && s.region != region) || (!node.empty() && s.node != node)) continue;
      b.matches += s.matches;
      b.capacity += s.capacity;
      b.players += s.players;
      b.memory += s.memoryMb;
      b.requests += s.requests;
      b.network = std::max(b.network, s.network);
      b.workers = std::max(b.workers, s.workers);
      b.wait = std::max(b.wait, s.waitMs);
    }
  }

  const auto series = [&](auto value) {
    json::array out;
    for (const Bucket& b : buckets) {
      if (b.samples == 0) out.push_back(nullptr);
      else out.push_back(tidy(value(b)));
    }
    return out;
  };
  const auto average = [&](double Bucket::* what) {
    return series([what](const Bucket& b) { return b.*what / b.samples; });
  };
  const auto worst = [&](double Bucket::* what) { return series([what](const Bucket& b) { return b.*what; }); };
  return {{"start", start},
          {"step", step},
          {"online", average(&Bucket::online)},
          {"queued", average(&Bucket::queued)},
          {"players", average(&Bucket::players)},
          {"matches", average(&Bucket::matches)},
          {"capacity", series([](const Bucket& b) { return b.capacity; })},
          {"memory_mb", average(&Bucket::memory)},
          {"requests", average(&Bucket::requests)},
          {"network", worst(&Bucket::network)},
          {"workers", worst(&Bucket::workers)},
          {"wait_ms", worst(&Bucket::wait)}};
}

HttpResponse Monitor::answer(const HttpRequest& request) {
  const bool acts = request.path == "/api/act";
  if (request.isPost && !acts) return {.status = 405, .body = "only GET"};
  if (request.path == "/healthz") return {.body = "ok\n"};  // for whatever restarts dead processes
  if (!request.path.starts_with("/api/") && request.path != "/metrics") {
    const auto file = files_.find(request.path == "/" ? "/index.html" : request.path);
    if (file != files_.end()) return file->second;
    // Not a file by its name, so somebody has mistyped the address of the page, or copied more than it.
    if (request.path.find('.') == std::string::npos) return {.status = 302, .body = "The page is at /\n", .location = "/"};
    return {.status = 404, .body = "There is nothing here."};
  }
  constexpr std::string_view kBearer = "Bearer ";
  const std::string_view given = request.authorization;
  const std::string_view key = given.starts_with(kBearer) ? given.substr(kBearer.size()) : std::string_view();
  const bool isAdmin = !config_.adminKey.empty() && secretsEqual(key, config_.adminKey);
  if (!isAdmin && (config_.key.empty() || !secretsEqual(key, config_.key)))
    return jsonResponse(401, {{"error", "wrong_key"}}, given.empty() ? milliseconds(0) : kWrongKeyDelay);

  const auto query = [&](const char* name) {
    const auto it = request.query.find(name);
    return it == request.query.end() ? std::string() : it->second;
  };
  if (acts) {
    if (!isAdmin) return jsonResponse(403, {{"error", "This key is only for looking."}});
    if (!request.isPost) return jsonResponse(405, {{"error", "Use POST."}});
    boost::system::error_code ec;
    const json::value order = json::parse(request.body, ec);
    if (ec || !order.is_object()) return jsonResponse(400, {{"error", "That is not a JSON object."}});
    const json::object result = hooks_.act(order.get_object());
    return jsonResponse(result.contains("error") ? 400 : 200, result);
  }
  if (request.path == "/metrics")
    return {.type = "text/plain; version=0.0.4; charset=utf-8", .body = hooks_.metrics()};
  if (request.path == "/api/status") {
    json::object status = hooks_.status();
    status["events"] = events();
    if (isAdmin) status["desk"] = hooks_.desk();
    return jsonResponse(200, status);
  }
  if (request.path == "/api/history") {
    const std::string seconds = query("seconds");
    const int span = seconds == "900" ? 900 : seconds == "3600" ? 3600 : seconds == "86400" ? 86400 : 0;
    if (span == 0) return jsonResponse(400, {{"error", "seconds must be 900, 3600 or 86400"}});
    return jsonResponse(200, history(span, query("region"), query("server"), unixMs()));
  }
  return jsonResponse(404, {{"error", "not_found"}});
}

// Read once, so that no request ever reaches for a file, and none can ask for another one.
void Monitor::loadFiles() {
  namespace fs = std::filesystem;
  std::error_code ec;
  if (!config_.files.empty() && fs::is_directory(config_.files, ec))
    for (const auto& entry : fs::recursive_directory_iterator(config_.files, ec)) {
      if (!entry.is_regular_file() || entry.file_size() > kLargestFile) continue;
      std::ifstream in(entry.path(), std::ios::binary);
      std::ostringstream body;
      body << in.rdbuf();
      const std::string path = "/" + fs::relative(entry.path(), config_.files).generic_string();
      files_[path] = {.type = typeOf(entry.path()), .body = body.str(), .cacheable = path.starts_with("/assets/")};
    }
  if (!files_.contains("/index.html"))
    files_["/index.html"] = {.body = "The page has not been built yet. Run: cd monitor && npm install && npm run build\n"
                                     "Then start the coordinator again, with --monitor-files if it is not in monitor/dist.\n"};
}

}  // namespace wf
