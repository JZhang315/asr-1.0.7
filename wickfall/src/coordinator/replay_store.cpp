#include "coordinator/replay_store.hpp"

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <vector>

#include "net/util.hpp"

namespace wf {
namespace {

namespace fs = std::filesystem;
constexpr std::string_view kEnding = ".wfr";
constexpr std::string_view kUnfinished = ".new";
constexpr std::string_view kMagic = "WFR1";

// Names of files are made from these, so nothing else may pass.
bool isMatchId(std::string_view id) {
  return !id.empty() && id.size() <= 64 &&
         std::all_of(id.begin(), id.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

std::int64_t modifiedAt(const fs::path& file) {
  const auto age = fs::file_time_type::clock::now() - fs::last_write_time(file);
  return std::time(nullptr) - std::chrono::duration_cast<std::chrono::seconds>(age).count();
}

}  // namespace

ReplayStore::ReplayStore(Config config) : config_(std::move(config)) {
  if (!isOn()) return;
  std::error_code ec;
  std::vector<fs::path> unfinished;  // the process was stopped while it wrote them
  for (const auto& entry : fs::directory_iterator(config_.folder, ec)) {
    const std::string id = entry.path().stem().string();
    if (entry.path().extension() == kUnfinished && entry.path().stem().extension() == kEnding) unfinished.push_back(entry.path());
    if (entry.path().extension() != kEnding || !isMatchId(id) || !entry.is_regular_file()) continue;
    sizes_[id] = static_cast<std::int64_t>(entry.file_size());
    bytes_ += sizes_[id];
    byAge_.push_back({modifiedAt(entry.path()), id});
  }
  std::sort(byAge_.begin(), byAge_.end());
  for (const auto& path : unfinished) fs::remove(path, ec);
}

std::string ReplayStore::pathOf(const std::string& matchId) const { return config_.folder + "/" + matchId + std::string(kEnding); }

void ReplayStore::put(const std::string& matchId, std::string_view file) {
  if (!isOn() || !isMatchId(matchId) || sizes_.contains(matchId) || !file.starts_with(kMagic)) return;
  try {
    if (fs::create_directories(config_.folder)) fs::permissions(config_.folder, fs::perms::owner_all);
    const std::string path = pathOf(matchId), fresh = path + std::string(kUnfinished);
    std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
    fs::permissions(fresh, fs::perms::owner_read | fs::perms::owner_write);  // there are names in it
    out.write(file.data(), static_cast<std::streamsize>(file.size()));
    out.close();
    if (!out) throw std::runtime_error("cannot write " + fresh);
    fs::rename(fresh, path);
  } catch (const std::exception& e) {
    std::error_code ignored;
    fs::remove(pathOf(matchId) + std::string(kUnfinished), ignored);
    return logLine(std::string("replay not saved: ") + e.what(), Level::Warning);
  }
  sizes_[matchId] = static_cast<std::int64_t>(file.size());
  bytes_ += static_cast<std::int64_t>(file.size());
  byAge_.push_back({std::time(nullptr), matchId});
}

std::optional<std::int64_t> ReplayStore::sizeOf(const std::string& matchId) const {
  const auto it = sizes_.find(matchId);
  return it == sizes_.end() ? std::nullopt : std::optional(it->second);
}

std::optional<std::string> ReplayStore::read(const std::string& matchId, std::int64_t from, std::size_t length) const {
  const auto size = sizeOf(matchId);
  if (!size || from < 0 || from > *size) return std::nullopt;
  std::string part(std::min(length, static_cast<std::size_t>(*size - from)), '\0');
  std::ifstream in(pathOf(matchId), std::ios::binary);
  in.seekg(from);
  in.read(part.data(), static_cast<std::streamsize>(part.size()));
  if (static_cast<std::size_t>(in.gcount()) != part.size()) return std::nullopt;  // someone has deleted it
  return part;
}

void ReplayStore::forgetOldest() {
  const std::string id = byAge_.front().second;
  byAge_.pop_front();
  std::error_code ignored;
  fs::remove(pathOf(id), ignored);
  bytes_ -= sizes_[id];
  sizes_.erase(id);
}

void ReplayStore::tidy(std::int64_t nowSeconds) {
  while (!byAge_.empty() && (nowSeconds - byAge_.front().first > std::int64_t{config_.days} * 86400 || bytes_ > config_.maxMb * 1024 * 1024))
    forgetOldest();
}

}  // namespace wf
