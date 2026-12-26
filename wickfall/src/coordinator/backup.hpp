#pragma once
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace wf {

// Looks after the journals, on a thread of its own so that nobody ever waits for the disk: once
// a second it makes the system really write down what is new, and every few hours it copies them.
// They only ever grow at the end, so a copy of the first n bytes is one of that moment.
class Backup {
 public:
  struct Config {
    std::vector<std::string> files;  // those that are empty are ignored
    std::string folder;              // empty: no copies
    std::chrono::seconds every{6 * 3600};
    std::size_t kept = 28;  // of each file; the oldest go
  };
  explicit Backup(Config config);
  ~Backup();

  struct State {
    std::int64_t last = 0;  // unix seconds; 0: never
    std::string trouble;    // empty if all is well
  };
  State state() const;

 private:
  void run();
  void sync(const std::string& file);
  void copy(const std::string& file, std::int64_t now) const;
  std::vector<std::string> copiesOf(const std::string& file) const;  // oldest first

  const Config config_;
  std::map<std::string, std::uintmax_t> synced_;  // up to which size
  mutable std::mutex mutex_;
  std::condition_variable stop_;
  bool stopped_ = false;
  State state_;
  std::thread thread_;
};

}  // namespace wf
