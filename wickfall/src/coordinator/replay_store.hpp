#pragma once
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace wf {

// Recorded matches, one file each, in a folder. Kept for some days, or until they take up too
// much room; the oldest go first. Losing one is a pity but no harm, so trouble with the disk
// is logged and otherwise ignored.
class ReplayStore {
 public:
  struct Config {
    std::string folder;  // empty: keep none
    int days = 30;
    std::int64_t maxMb = 10000;
  };
  explicit ReplayStore(Config config);  // finds what is there already

  bool isOn() const { return !config_.folder.empty(); }
  void put(const std::string& matchId, std::string_view file);
  std::optional<std::int64_t> sizeOf(const std::string& matchId) const;
  std::optional<std::string> read(const std::string& matchId, std::int64_t from, std::size_t length) const;
  void tidy(std::int64_t nowSeconds);

  std::size_t count() const { return sizes_.size(); }
  std::int64_t bytes() const { return bytes_; }

 private:
  std::string pathOf(const std::string& matchId) const;
  void forgetOldest();

  Config config_;
  std::unordered_map<std::string, std::int64_t> sizes_;
  std::deque<std::pair<std::int64_t, std::string>> byAge_;  // when, in unix seconds; oldest first
  std::int64_t bytes_ = 0;
};

}  // namespace wf
