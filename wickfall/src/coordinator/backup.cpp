#include "coordinator/backup.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace wf {
namespace {

namespace fs = std::filesystem;

void writeDown(const std::string& path) {
  const int file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (file < 0) throw std::runtime_error("cannot open " + path);
  const int failed = ::fdatasync(file);
  ::close(file);
  if (failed != 0) throw std::runtime_error("cannot write to the disk: " + path);
}

std::string stamp(std::int64_t at) {
  const std::time_t time = at;
  std::tm tm{};
  gmtime_r(&time, &tm);
  char text[32];
  std::strftime(text, sizeof text, "%Y%m%dT%H%M%SZ", &tm);
  return text;
}

}  // namespace

Backup::Backup(Config config) : config_(std::move(config)) {
  if (!config_.folder.empty())  // how long ago was the last one?
    for (const auto& file : config_.files) {
      const auto copies = file.empty() ? std::vector<std::string>() : copiesOf(file);
      std::error_code ec;
      const auto age = copies.empty() ? fs::file_time_type::duration::max() : fs::file_time_type::clock::now() - fs::last_write_time(copies.back(), ec);
      if (!copies.empty() && !ec) state_.last = std::time(nullptr) - std::chrono::duration_cast<std::chrono::seconds>(age).count();
      break;
    }
  thread_ = std::thread([this] { run(); });
}

Backup::~Backup() {
  {
    const std::lock_guard lock(mutex_);
    stopped_ = true;
  }
  stop_.notify_all();
  thread_.join();
}

Backup::State Backup::state() const {
  const std::lock_guard lock(mutex_);
  return state_;
}

void Backup::run() {
  std::int64_t last = state().last;
  std::int64_t next = last + config_.every.count();
  std::string copyTrouble;  // stays until it works
  while (true) {
    const std::int64_t now = std::time(nullptr);
    std::string trouble;
    try {
      for (const auto& file : config_.files)
        if (!file.empty()) sync(file);
    } catch (const std::exception& e) {
      trouble = e.what();
    }
    if (!config_.folder.empty() && now >= next) {
      try {
        for (const auto& file : config_.files)
          if (!file.empty()) copy(file, now);
        last = now;
        copyTrouble.clear();
        next = now + config_.every.count();
      } catch (const std::exception& e) {
        copyTrouble = std::string("no backup could be made: ") + e.what();
        next = now + std::min<std::int64_t>(config_.every.count(), 300);
      }
    }
    std::unique_lock lock(mutex_);
    state_ = {last, trouble.empty() ? copyTrouble : trouble};
    if (stop_.wait_for(lock, std::chrono::seconds(1), [this] { return stopped_; })) return;
  }
}

void Backup::sync(const std::string& file) {
  const std::uintmax_t size = fs::file_size(file);
  const auto known = synced_.find(file);
  if (known != synced_.end() && known->second == size) return;
  writeDown(file);
  if (known == synced_.end()) writeDown(fs::absolute(file).parent_path().string());  // that the file is there at all
  synced_[file] = size;
}

std::vector<std::string> Backup::copiesOf(const std::string& file) const {
  const std::string name = fs::path(file).stem().string() + "-", ending = fs::path(file).extension().string();
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(config_.folder, ec)) {
    const std::string found = entry.path().filename().string();
    if (found.starts_with(name) && found.ends_with(ending) && found.size() == name.size() + 16 + ending.size()) out.push_back(entry.path().string());
  }
  std::sort(out.begin(), out.end());  // the time is in their names
  return out;
}

void Backup::copy(const std::string& file, std::int64_t now) const {
  if (fs::create_directories(config_.folder)) fs::permissions(config_.folder, fs::perms::owner_all);
  const std::string path = (fs::path(config_.folder) / (fs::path(file).stem().string() + "-" + stamp(now) + fs::path(file).extension().string())).string();
  const std::string fresh = path + ".new";
  {
    std::uintmax_t left = fs::file_size(file);
    std::ifstream in(file, std::ios::binary);
    std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
    fs::permissions(fresh, fs::perms::owner_read | fs::perms::owner_write);  // there are names in it
    std::vector<char> part(1 << 20);
    while (left > 0 && in && out) {
      in.read(part.data(), static_cast<std::streamsize>(std::min<std::uintmax_t>(left, part.size())));
      out.write(part.data(), in.gcount());
      left -= static_cast<std::uintmax_t>(in.gcount());
    }
    out.close();
    if (left > 0 || !out) {
      std::error_code ignored;
      fs::remove(fresh, ignored);
      throw std::runtime_error("cannot copy " + file + " to " + config_.folder);
    }
  }
  writeDown(fresh);
  fs::rename(fresh, path);
  const auto copies = copiesOf(file);
  for (std::size_t i = 0; i + config_.kept < copies.size(); ++i) fs::remove(copies[i]);
}

}  // namespace wf
