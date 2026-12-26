#include "coordinator/moderation.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <set>

namespace wf {
namespace {

constexpr std::size_t kActionsKept = 1000;
constexpr std::size_t kReportsKept = 50;  // about one player
constexpr std::int64_t kDay = 86400;
constexpr std::int64_t kReportsMatter = 30 * kDay;
constexpr std::size_t kReportsPerDay = 20;  // by one player
constexpr std::array<std::string_view, 4> kReasons{"cheating", "teaming", "name", "other"};

json::object line(AccountId account, const Moderation::Ban& b) {
  return {{"t", "ban"}, {"account", account}, {"until", b.until}, {"reason", b.reason}, {"at", b.at}};
}
json::object line(const Moderation::Service& s) {
  return {{"t", "service"}, {"notice", s.notice}, {"maintenance_at", s.maintenanceAt}, {"min_build", s.minBuild}};
}
json::object line(const Moderation::Report& r) {
  return {{"t", "report"}, {"by", r.by}, {"about", r.about}, {"match", r.match}, {"reason", r.reason}, {"text", r.text}, {"at", r.at}};
}
json::object line(const Moderation::Action& a) { return {{"t", "action"}, {"at", a.at}, {"by", a.by}, {"what", a.what}}; }

std::string text(const json::object& o, std::string_view key) { return std::string(o.at(key).as_string()); }

}  // namespace

Moderation::Moderation(std::string path, std::int64_t now) : journal_(std::move(path), "moderation journal") {
  journal_.read([this](const json::object& o) { load(o); });
  std::erase_if(bans_, [&](const auto& b) { return b.second.until != 0 && b.second.until <= now; });
  for (auto& [about, list] : reports_) std::erase_if(list, [&](const Report& r) { return r.at <= now - kReportsMatter; });
  std::erase_if(reports_, [](const auto& r) { return r.second.empty(); });
  journal_.rewrite([this](const Journal::Write& write) {
    write(line(service_));
    for (const auto& [account, b] : bans_) write(line(account, b));
    for (const auto& [about, list] : reports_)
      for (const Report& r : list) write(line(r));
    for (const Action& a : actions_) write(line(a));
  });
}

void Moderation::load(const json::object& o) {
  const std::string type = text(o, "t");
  if (type == "ban") {
    bans_[o.at("account").as_int64()] = {o.at("until").as_int64(), text(o, "reason"), o.at("at").as_int64()};
  } else if (type == "lift") {
    bans_.erase(o.at("account").as_int64());
  } else if (type == "service") {
    service_ = {text(o, "notice"), o.at("maintenance_at").as_int64(), getInt(o, "min_build", 0, INT_MAX).value_or(0)};
  } else if (type == "report") {
    remember({o.at("by").as_int64(), o.at("about").as_int64(), text(o, "match"), text(o, "reason"), text(o, "text"), o.at("at").as_int64()});
  } else if (type == "settled") {
    reports_.erase(o.at("account").as_int64());
  } else if (type == "action") {
    actions_.push_back({o.at("at").as_int64(), text(o, "by"), text(o, "what")});
    if (actions_.size() > kActionsKept) actions_.pop_front();
  }
}

const Moderation::Ban* Moderation::banOf(AccountId account, std::int64_t now) const {
  const auto it = bans_.find(account);
  return it != bans_.end() && (it->second.until == 0 || it->second.until > now) ? &it->second : nullptr;
}

void Moderation::ban(AccountId account, Ban ban) {
  journal_.append(line(account, ban));
  bans_[account] = std::move(ban);
}

bool Moderation::lift(AccountId account) {
  if (bans_.erase(account) == 0) return false;
  journal_.append({{"t", "lift"}, {"account", account}});
  return true;
}

std::vector<std::pair<AccountId, Moderation::Ban>> Moderation::bans(std::int64_t now) const {
  std::vector<std::pair<AccountId, Ban>> out;
  for (const auto& [account, b] : bans_)
    if (banOf(account, now) != nullptr) out.emplace_back(account, b);
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.second.at > b.second.at; });
  return out;
}

void Moderation::setService(Service service) {
  service_ = std::move(service);
  journal_.append(line(service_));
}

bool Moderation::isReason(std::string_view reason) { return std::find(kReasons.begin(), kReasons.end(), reason) != kReasons.end(); }

bool Moderation::report(Report report) {
  if (const auto known = reports_.find(report.about); known != reports_.end())
    for (const Report& r : known->second)
      if (r.by == report.by && r.match == report.match) return true;
  auto& times = reportedAt_[report.by];
  while (!times.empty() && times.front() <= report.at - kDay) times.pop_front();
  if (times.size() >= kReportsPerDay) return false;
  journal_.append(line(report));
  remember(std::move(report));
  return true;
}

void Moderation::remember(Report report) {
  reportedAt_[report.by].push_back(report.at);
  auto& list = reports_[report.about];
  list.push_back(std::move(report));
  if (list.size() > kReportsKept) list.erase(list.begin());
}

std::vector<Moderation::Suspect> Moderation::suspects(std::size_t most, std::int64_t now) const {
  std::vector<Suspect> out;
  for (const auto& [account, list] : reports_) {
    Suspect s{account, 0, {}};
    std::set<AccountId> people;
    for (auto r = list.rbegin(); r != list.rend(); ++r) {
      if (r->at <= now - kReportsMatter) continue;
      s.reports.push_back(*r);
      people.insert(r->by);
    }
    s.reporters = people.size();
    if (s.reporters > 0) out.push_back(std::move(s));
  }
  std::sort(out.begin(), out.end(), [](const Suspect& a, const Suspect& b) {
    return a.reporters != b.reporters ? a.reporters > b.reporters : a.reports.front().at > b.reports.front().at;
  });
  if (out.size() > most) out.resize(most);
  return out;
}

std::size_t Moderation::reportsAbout(AccountId account) const {
  const auto it = reports_.find(account);
  return it == reports_.end() ? 0 : it->second.size();
}

void Moderation::settle(AccountId account) {
  if (reports_.erase(account) > 0) journal_.append({{"t", "settled"}, {"account", account}});
}

void Moderation::log(Action action) {
  journal_.append(line(action));
  actions_.push_back(std::move(action));
  if (actions_.size() > kActionsKept) actions_.pop_front();
}

}  // namespace wf
