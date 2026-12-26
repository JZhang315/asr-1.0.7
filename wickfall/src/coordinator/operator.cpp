// What operators can do, by way of the monitor. Part of Coordinator.
#include <algorithm>
#include <ctime>

#include "coordinator/coordinator.hpp"
#include "net/messages.hpp"

namespace wf {
namespace {

constexpr std::size_t kMostFound = 20;
constexpr std::size_t kMostSuspects = 50;
constexpr std::size_t kActionsShown = 100;
constexpr int kLongestBan = 24 * 366 * 10;  // hours

json::object no(std::string_view why) { return {{"error", why}}; }

json::object describe(const Moderation::Ban& b) {
  return {{"until", b.until == 0 ? json::value(nullptr) : json::value(b.until)}, {"reason", b.reason}, {"at", b.at}};
}

}  // namespace

json::object Coordinator::describePlayer(const Profile& p) const {
  const auto* ban = moderation_.banOf(p.id, std::time(nullptr));
  const MatchRecord* match = servers_.matchOf(p.id);
  constexpr std::string_view kSteam = "steam:";
  return {{"account", p.id},
          {"name", p.name},
          {"steam", p.identity.starts_with(kSteam) ? json::value(p.identity.substr(kSteam.size())) : json::value(nullptr)},
          {"rating", p.rating},
          {"games", p.games},
          {"online", sessions_.isOnline(p.id)},
          {"match", match != nullptr ? json::value(match->id) : json::value(nullptr)},
          {"reports", moderation_.reportsAbout(p.id)},
          {"ban", ban != nullptr ? json::value(describe(*ban)) : json::value(nullptr)}};
}

// Has names in it, unlike everything else that the monitor shows.
json::object Coordinator::desk() const {
  const std::int64_t now = std::time(nullptr);
  const auto& service = moderation_.service();
  json::array suspects;
  for (const auto& s : moderation_.suspects(kMostSuspects, now)) {
    const Profile* p = profiles_.find(s.account);
    if (p == nullptr) continue;
    json::object suspect = describePlayer(*p);
    json::array reports;
    for (const auto& r : s.reports)
      reports.push_back(json::object{{"by", r.by}, {"match", r.match}, {"reason", r.reason}, {"text", r.text}, {"at", r.at}});
    suspect["reporters"] = s.reporters;
    suspect["list"] = std::move(reports);
    suspects.push_back(std::move(suspect));
  }
  json::array banned;
  for (const auto& [account, ban] : moderation_.bans(now))
    if (const Profile* p = profiles_.find(account)) banned.push_back(describePlayer(*p));
  json::array actions;
  for (auto a = moderation_.actions().rbegin(); a != moderation_.actions().rend() && actions.size() < kActionsShown; ++a)
    actions.push_back(json::object{{"at", a->at}, {"by", a->by}, {"what", a->what}});
  return {{"notice", service.notice},
          {"maintenance_at", service.maintenanceAt == 0 ? json::value(nullptr) : json::value(service.maintenanceAt)},
          {"min_build", service.minBuild},
          {"suspects", std::move(suspects)},
          {"banned", std::move(banned)},
          {"actions", std::move(actions)}};
}

// Everything but looking for someone is written down, with the name the operator gave.
json::object Coordinator::act(const json::object& o) {
  const std::int64_t now = std::time(nullptr);
  const std::string what = getString(o, "do", 32).value_or("");
  if (what == "find") {
    json::array found;
    for (const Profile* p : profiles_.search(getString(o, "text", 64).value_or(""), kMostFound)) found.push_back(describePlayer(*p));
    return {{"players", std::move(found)}};
  }

  const std::string by = getString(o, "by", 32).value_or("");
  if (!validName(by)) return no("Say who you are, in plain letters.");
  const auto done = [&](std::string text) {
    std::replace_if(text.begin(), text.end(), [](unsigned char c) { return c < 32; }, ' ');  // one line in the log
    logLine("operator " + by + ": " + text);
    moderation_.log({now, by, std::move(text)});
    return json::object{{"done", true}};
  };

  if (what == "ban" || what == "unban" || what == "rename" || what == "settle") {
    const Profile* p = profiles_.find(getInt(o, "account").value_or(0));
    if (p == nullptr) return no("There is no such player.");
    const std::string who = p->name + " (" + std::to_string(p->id) + ")";
    if (what == "ban") {
      const auto hours = getInt(o, "hours", 0, kLongestBan);  // 0: for good
      const std::string reason = getString(o, "reason", 200).value_or("");
      if (!hours || reason.empty()) return no("A ban needs a length and a reason, which the player will read.");
      moderation_.ban(p->id, {*hours == 0 ? 0 : now + std::int64_t{*hours} * 3600, reason, now});
      moderation_.settle(p->id);
      shutOut(p->id);
      return done("banned " + who + (*hours == 0 ? " for good" : " for " + std::to_string(*hours) + " hours") + ": " + reason);
    }
    if (what == "unban") return moderation_.lift(p->id) ? done("lifted the ban of " + who) : no("This player is not banned.");
    if (what == "settle") {
      moderation_.settle(p->id);
      return done("settled the reports about " + who);
    }
    const std::string name = getString(o, "name", 64).value_or("");
    if (!validName(name)) return no("Names have 1 to 20 plain letters, digits, spaces, - and _.");
    profiles_.rename(p->id, name);
    if (sessions_.exists(p->id)) shareProfile(p->id);
    if (const Group* party = parties_.of(p->id)) shareParty(*party);
    if (const Group* lobby = lobbies_.of(p->id)) shareLobby(*lobby);
    return done("renamed " + who + " to " + name);
  }

  if (what == "notice" || what == "maintenance" || what == "min_build") {
    Moderation::Service service = moderation_.service();
    std::string text;
    if (what == "notice") {
      const auto notice = getString(o, "text", 500);
      if (!notice) return no("A notice may have up to 500 characters.");
      service.notice = *notice;
      text = notice->empty() ? "removed the notice" : "told everyone: " + *notice;
    } else if (what == "maintenance") {
      const auto minutes = getInt(o, "in_minutes", 0, 7 * 24 * 60);
      const bool on = getBool(o, "on", false);
      if (on && !minutes) return no("When should it begin?");
      service.maintenanceAt = on ? now + std::int64_t{*minutes} * 60 : 0;
      text = on ? "maintenance in " + std::to_string(*minutes) + " minutes" : "ended the maintenance";
    } else {
      const auto build = getInt(o, "build", 0, 2000000000);
      if (!build) return no("The build is a number.");
      service.minBuild = *build;
      text = "games older than build " + std::to_string(*build) + " have to update";
    }
    moderation_.setService(std::move(service));
    if (what != "min_build") sessions_.sendToAll(serviceNotice());
    return done(std::move(text));
  }

  if (what == "cancel_match") {
    const std::string matchId = getString(o, "match", 64).value_or("");
    return servers_.cancel(matchId, "stopped_by_operator") ? done("stopped match " + matchId) : no("This match is not running any more.");
  }
  if (what == "drain") {
    const std::string server = getString(o, "server", 64).value_or("");
    return servers_.drain(server) ? done("told " + server + " to finish its matches and stop") : no("This server is not connected.");
  }
  return no("Unknown order.");
}

void Coordinator::shutOut(AccountId account) {
  const auto* ban = moderation_.banOf(account, std::time(nullptr));
  if (ban == nullptr) return;
  leaveQueue(account);
  leaveLobby(account);
  leaveParty(account);
  if (const MatchRecord* match = servers_.matchOf(account)) servers_.expel(*match, account);
  json::object why = errorMessage("banned");
  why["until"] = ban->until == 0 ? json::value(nullptr) : json::value(ban->until);
  why["reason"] = ban->reason;
  sessions_.dismiss(account, why);
}

}  // namespace wf
