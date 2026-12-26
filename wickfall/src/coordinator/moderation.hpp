#pragma once
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "coordinator/journal.hpp"
#include "coordinator/profile_store.hpp"

namespace wf {

// Everything operators decide that has to outlast a restart: who is banned, what players are told,
// whether new matches may start; what players report about each other; and who decided what.
// Only keeps it. Times are unix seconds and passed in.
class Moderation {
 public:
  struct Ban {
    std::int64_t until = 0;  // 0: for good
    std::string reason;      // the player gets to read it
    std::int64_t at = 0;
  };
  struct Service {
    std::string notice;              // for everyone; empty: none
    std::int64_t maintenanceAt = 0;  // from then on no new matches; 0: none planned
    int minBuild = 0;                // older games have to update
  };
  struct Report {
    AccountId by = 0;
    AccountId about = 0;
    std::string match;
    std::string reason;
    std::string text;
    std::int64_t at = 0;
  };
  struct Suspect {
    AccountId account = 0;
    std::size_t reporters = 0;  // different people
    std::vector<Report> reports;  // newest first
  };
  struct Action {
    std::int64_t at = 0;
    std::string by;
    std::string what;
  };

  Moderation(std::string path, std::int64_t now);  // empty path: memory only

  const Ban* banOf(AccountId account, std::int64_t now) const;
  void ban(AccountId account, Ban ban);
  bool lift(AccountId account);
  std::vector<std::pair<AccountId, Ban>> bans(std::int64_t now) const;  // latest first

  const Service& service() const { return service_; }
  void setService(Service service);

  static bool isReason(std::string_view reason);
  // The same about the same match twice counts once. False if someone reports too much.
  bool report(Report report);
  std::vector<Suspect> suspects(std::size_t most, std::int64_t now) const;  // reported by the most people first
  std::size_t reportsAbout(AccountId account) const;
  void settle(AccountId account);  // someone has looked at it: forget the reports

  void log(Action action);
  const std::deque<Action>& actions() const { return actions_; }  // oldest first

 private:
  void load(const json::object& line);
  void remember(Report report);

  Journal journal_;
  std::map<AccountId, Ban> bans_;
  Service service_;
  std::map<AccountId, std::vector<Report>> reports_;           // by whom they are about
  std::map<AccountId, std::deque<std::int64_t>> reportedAt_;  // by who made them
  std::deque<Action> actions_;
};

}  // namespace wf
