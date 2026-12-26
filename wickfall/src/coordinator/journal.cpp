#include "coordinator/journal.hpp"

#include <filesystem>
#include <stdexcept>

#include "net/util.hpp"

namespace wf {

Journal::Journal(std::string path, std::string what) : path_(std::move(path)), what_(std::move(what)) {}

void Journal::read(const std::function<void(const json::object&)>& take) {
  std::ifstream in(path_);
  if (path_.empty() || !in) return;  // first run
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty()) continue;
    boost::system::error_code ec;
    const json::value v = json::parse(line, ec);
    if (ec || !v.is_object()) {
      // A torn final line is what a crash mid-write leaves behind. Anything
      // earlier is real corruption, and guessing would lose what was in it.
      if (in.peek() == std::ifstream::traits_type::eof()) {
        logLine(what_ + ": dropped an incomplete final line");
        break;
      }
      throw std::runtime_error(what_ + " is corrupt: " + path_);
    }
    take(v.get_object());
  }
}

void Journal::rewrite(const std::function<void(const Write&)>& everything) {
  if (path_.empty()) return;
  namespace fs = std::filesystem;
  const std::string fresh = path_ + ".new";
  {
    std::ofstream out(fresh, std::ios::trunc);
    fs::permissions(fresh, fs::perms::owner_read | fs::perms::owner_write);
    everything([&out](const json::object& line) { out << json::serialize(line) << '\n'; });
    out.flush();
    if (!out) throw std::runtime_error("cannot write " + fresh);
  }
  fs::rename(fresh, path_);
  out_.open(path_, std::ios::app);
  if (!out_) throw std::runtime_error("cannot open " + path_);
}

void Journal::append(const json::object& line) {
  if (path_.empty()) return;
  out_ << json::serialize(line) << '\n' << std::flush;
  // Carrying on would mean promising things that are forgotten at the next start.
  if (!out_) throw std::runtime_error("cannot write to " + what_ + " " + path_);
}

}  // namespace wf
