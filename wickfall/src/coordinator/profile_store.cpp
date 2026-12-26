#include "coordinator/profile_store.hpp"

#include <algorithm>
#include <cctype>
#include <climits>

#include "net/util.hpp"

namespace wf {
namespace {

constexpr std::size_t kClosedRemembered = 20000;
constexpr std::size_t kRecentKept = 20;

json::object profileLine(const Profile& p) {
  json::array recent;
  for (const auto& r : p.recent) recent.push_back(json::array{r.match, r.place, r.delta, r.endedAt});
  return {{"t", "profile"},   {"id", p.id},     {"name", p.name},   {"identity", p.identity},
          {"rating", p.rating}, {"peak", p.peak}, {"games", p.games}, {"wins", p.wins},
          {"top4", p.topFours}, {"xp", p.xp},     {"wax", p.wax},     {"recent", std::move(recent)}};
}

json::object closedLine(const std::string& id, json::array changes, std::int64_t endedAt) {
  return {{"t", "closed"}, {"id", id}, {"at", endedAt}, {"changes", std::move(changes)}};
}

int asInt(const json::value& v) { return static_cast<int>(v.as_int64()); }
std::string asText(const json::value& v) { return std::string(v.as_string()); }

}  // namespace

ProfileStore::ProfileStore(std::string path) : journal_(std::move(path), "profile journal") {
  journal_.read([this](const json::object& line) { load(line); });
  journal_.rewrite([this](const Journal::Write& write) {
    for (const auto& [id, p] : profiles_) write(profileLine(p));
    for (const auto& id : closedOrder_) write(closedLine(id, {}, 0));
  });
}

void ProfileStore::load(const json::object& o) {
  if (o.at("t").as_string() == "profile") {
    Profile p;
    p.id = o.at("id").as_int64();
    p.name = asText(o.at("name"));
    // Files from before Steam login held only a token hash, and no progression.
    p.identity = o.contains("identity") ? asText(o.at("identity")) : "token:" + asText(o.at("token"));
    p.rating = asInt(o.at("rating"));
    p.peak = asInt(o.at("peak"));
    p.games = asInt(o.at("games"));
    p.wins = asInt(o.at("wins"));
    p.topFours = asInt(o.at("top4"));
    p.xp = getInt(o, "xp", 0, INT_MAX).value_or(0);
    p.wax = getInt(o, "wax", 0, INT_MAX).value_or(0);
    for (const auto& r : o.at("recent").as_array())
      p.recent.push_back({asText(r.at(0)), asInt(r.at(1)), asInt(r.at(2)), r.at(3).as_int64()});
    put(std::move(p));
  } else {
    const std::string id = asText(o.at("id"));
    rememberClosed(id);
    for (const auto& c : o.at("changes").as_array()) {
      const auto extra = [&](std::size_t i) { return c.as_array().size() > i ? asInt(c.at(i)) : 0; };
      apply(id, {c.at(0).as_int64(), asInt(c.at(1)), asInt(c.at(2)), extra(3), extra(4)}, o.at("at").as_int64());
    }
  }
}

void ProfileStore::put(Profile profile) {
  nextId_ = std::max(nextId_, profile.id + 1);
  byIdentity_[profile.identity] = profile.id;
  if (profile.games > 0) ladder_.insert({-profile.rating, profile.id});
  profiles_[profile.id] = std::move(profile);
}

void ProfileStore::apply(const std::string& matchId, const Change& c, std::int64_t endedAt) {
  const auto it = profiles_.find(c.account);
  if (it == profiles_.end()) return;
  Profile& p = it->second;
  ladder_.erase({-p.rating, p.id});
  p.rating += c.delta;
  p.peak = std::max(p.peak, p.rating);
  ++p.games;
  if (c.place == 1) ++p.wins;
  if (c.place <= 4) ++p.topFours;
  p.xp += c.xp;
  p.wax += c.wax;
  p.recent.push_front({matchId, c.place, c.delta, endedAt});
  if (p.recent.size() > kRecentKept) p.recent.pop_back();
  ladder_.insert({-p.rating, p.id});
}

const Profile& ProfileStore::create(std::string name, std::string identity) {
  Profile p;
  p.id = nextId_;
  p.name = std::move(name);
  p.identity = std::move(identity);
  journal_.append(profileLine(p));
  const auto id = p.id;
  put(std::move(p));
  return profiles_.at(id);
}

void ProfileStore::rename(AccountId id, std::string name) {
  Profile& p = profiles_.at(id);
  p.name = std::move(name);
  journal_.append(profileLine(p));
}

std::vector<const Profile*> ProfileStore::search(std::string_view text, std::size_t most) const {
  const auto small = [](std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
  };
  const std::string wanted = small(text);
  std::vector<const Profile*> exact, partly;
  if (wanted.empty()) return exact;
  for (const auto& [id, p] : profiles_) {
    const std::string name = small(p.name);
    if (std::to_string(id) == wanted || p.identity == "steam:" + wanted || name == wanted) exact.push_back(&p);
    else if (partly.size() < most && name.find(wanted) != std::string::npos) partly.push_back(&p);
  }
  exact.insert(exact.end(), partly.begin(), partly.end());
  if (exact.size() > most) exact.resize(most);
  return exact;
}

const Profile* ProfileStore::find(AccountId id) const {
  const auto it = profiles_.find(id);
  return it == profiles_.end() ? nullptr : &it->second;
}

const Profile* ProfileStore::findByIdentity(const std::string& identity) const {
  const auto it = byIdentity_.find(identity);
  return it == byIdentity_.end() ? nullptr : find(it->second);
}

std::vector<const Profile*> ProfileStore::leaders(std::size_t count) const {
  std::vector<const Profile*> out;
  for (const auto& [negativeRating, id] : ladder_) {
    if (out.size() == count) break;
    out.push_back(find(id));
  }
  return out;
}

bool ProfileStore::closeMatch(const std::string& matchId, const std::vector<Change>& changes, std::int64_t endedAt) {
  if (isClosed(matchId)) return false;
  json::array list;
  for (const auto& c : changes) list.push_back(json::array{c.account, c.delta, c.place, c.xp, c.wax});
  journal_.append(closedLine(matchId, std::move(list), endedAt));
  rememberClosed(matchId);
  for (const auto& c : changes) apply(matchId, c, endedAt);
  return true;
}

void ProfileStore::rememberClosed(const std::string& matchId) {
  if (!closed_.insert(matchId).second) return;
  closedOrder_.push_back(matchId);
  if (closedOrder_.size() > kClosedRemembered) {
    closed_.erase(closedOrder_.front());
    closedOrder_.pop_front();
  }
}

}  // namespace wf
