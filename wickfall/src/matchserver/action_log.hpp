#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace wf {

// Makes a player's actions safe to repeat. When a connection breaks, a client cannot
// know whether an action without an answer was carried out. So it numbers them, and
// sends the unanswered ones again once it is back: each is carried out only once, and
// a repetition just gets the same answer again.
class ActionLog {
 public:
  // What became of action `n`: an error code, or empty if it was carried out. Nothing
  // if it is new.
  std::optional<std::string_view> outcome(std::int64_t n) const {
    if (n > last_) return std::nullopt;
    const Entry& e = recent_[slot(n)];
    return e.n == n ? e.code : std::string_view("too_late");  // too long ago to remember
  }
  // `code` has to live forever, as string literals do.
  void record(std::int64_t n, std::string_view code) {
    recent_[slot(n)] = {n, code};
    last_ = n;
  }
  std::int64_t last() const { return last_; }

 private:
  struct Entry {
    std::int64_t n = 0;
    std::string_view code;
  };
  static constexpr std::size_t kRemembered = 128;  // far more than anyone does during one outage
  static std::size_t slot(std::int64_t n) { return static_cast<std::size_t>(n) % kRemembered; }

  std::array<Entry, kRemembered> recent_{};
  std::int64_t last_ = 0;
};

}  // namespace wf
