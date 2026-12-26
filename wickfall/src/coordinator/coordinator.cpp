#include "coordinator/coordinator.hpp"

#include <algorithm>
#include <ctime>

#include "coordinator/progression.hpp"
#include "coordinator/ranking.hpp"
#include "net/messages.hpp"

namespace wf {
namespace {

constexpr milliseconds kTick{200};
constexpr std::chrono::seconds kLoginWindow{20};  // on a mobile network the first message can take a while
constexpr std::chrono::seconds kAuthWindow{40};  // longer than a Steam request can take
constexpr int kMaxFailedLogins = 5;
constexpr std::chrono::minutes kKeepEndings{10};

// A Steam ticket alone can take 5120 characters.
LineConn::Limits clientLimits() {
  LineConn::Limits limits;
  limits.maxLine = 8192;
  return limits;
}

std::string_view stateName(Group::State state) {
  switch (state) {
    case Group::State::Open: return "open";
    case Group::State::Starting: return "starting";
    case Group::State::Playing: return "playing";
  }
  return "";
}

ServerAllocation::Config withEncryption(ServerAllocation::Config servers, const std::optional<TlsServer>& tls, bool allowPlain) {
  servers.tls = tls ? &*tls : nullptr;
  servers.encryptedOnly = tls && !allowPlain;
  return servers;
}

// Why someone is not let in, for them to read.
json::object about(const Moderation::Ban& ban) {
  return {{"until", ban.until == 0 ? json::value(nullptr) : json::value(ban.until)}, {"reason", ban.reason}};
}

std::set<AccountId> asSet(const std::vector<AccountId>& v) { return {v.begin(), v.end()}; }

}  // namespace

double nowSeconds() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }

Coordinator::Coordinator(asio::io_context& io, CoordinatorConfig config)
    : config_(std::move(config)),
      tls_(config_.tlsCert.empty() ? std::nullopt : std::optional<TlsServer>(std::in_place, config_.tlsCert, config_.tlsKey)),
      profiles_(config_.dataPath),
      moderation_(config_.moderationPath, std::time(nullptr)),
      backup_({{config_.dataPath, config_.moderationPath}, config_.backupFolder, config_.backupEvery, config_.backupsKept}),
      guard_(config_.maxUnknown),
      replays_(config_.replays),
      objects_([this](AccountId account, const json::object& m) { sessions_.send(account, m); }),
      matchmaker_(config_.matchmaking),
      servers_(io, withEncryption(config_.servers, tls_, config_.allowPlain),
               {.nameOf =
                    [this](AccountId id) {
                      const Profile* p = profiles_.find(id);
                      return p ? std::optional(p->name) : std::nullopt;
                    },
                .isClosed = [this](const std::string& matchId) { return profiles_.isClosed(matchId); },
                .onRunning = [this](const MatchRecord& m) { onRunning(m); },
                .onVoid = [this](const MatchRecord& m, std::string_view reason) { onVoid(m, reason); },
                .onResult = [this](const MatchRecord& m, const std::vector<Placement>& p, std::string_view replay) { onResult(m, p, replay); }}),
      timer_(io),
      listener_(io, config_.bind, config_.port, [this](tcp::socket s) { acceptClient(std::move(s)); }) {
  if (config_.steam)
    authenticator_ = std::make_unique<SteamAuthenticator>(io, *config_.steam);
  else
    authenticator_ = std::make_unique<DevAuthenticator>();
  if (config_.monitor) {
    monitor_ = std::make_unique<Monitor>(io, *config_.monitor, Monitor::Hooks{.status = [this] { return status(); },
                                                                            .sample = [this] { return sample(); },
                                                                            .metrics = [this] { return metrics(); },
                                                                            .desk = [this] { return desk(); },
                                                                            .act = [this](const json::object& order) { return act(order); }});
    setLogListener([this](std::string_view text, Level level) { monitor_->note(text, level); });
  }
  tick();
}

// ---------------------------------------------------------------- requests

void Coordinator::acceptClient(tcp::socket socket) {
  if (clients_ >= config_.maxClients) return;  // the socket closes as it goes out of scope
  auto pass = guard_.admit(socket);
  if (!pass) return;
  ++clients_;
  auto conn = std::make_shared<LineConn>(std::move(socket), clientLimits(), tls_ ? &*tls_ : nullptr, tls_ && !config_.allowPlain);
  auto client = std::make_shared<Client>();
  client->unknown = std::move(pass);
  std::weak_ptr<LineConn> weak = conn;
  conn->start(
      [this, weak, client](const json::object& m) {
        if (const auto c = weak.lock()) onMessage(c, client, m);
      },
      [this, weak, client] {
        --clients_;
        client->unknown.reset();
        if (const auto c = weak.lock()) sessions_.connectionLost(client->account, c);  // tick() sees to the rest
      });
  conn->setIdleLimit(kLoginWindow);
}

void Coordinator::answer(const ConnPtr& conn, std::optional<std::int64_t> requestId, Reply reply) {
  json::object message = std::move(reply.body);
  message["msg"] = reply.error.empty() ? wire::Ok : wire::Error;
  if (!reply.error.empty()) message["code"] = reply.error;
  if (requestId) message["id"] = *requestId;
  conn->send(message);
}

void Coordinator::onMessage(const ConnPtr& conn, const ClientPtr& client, const json::object& m) {
  const auto requestId = getInt(m, "id");
  const auto type = getString(m, "msg", 32);
  if (!type) return answer(conn, requestId, {.error = "missing_msg"});
  // Shared objects are updated along the way, so by the time a client reads `ok` it
  // has already seen the effect of its request.
  if (client->account != 0 && *type == wire::SpectateRequest) return spectate(conn, client->account, m);
  if (client->account != 0) return answer(conn, requestId, handle(client->account, *type, m));
  if (*type != wire::LoginRequest) return answer(conn, requestId, {.error = "login_first"});
  if (getInt(m, "version") != wire::kProtocolVersion) return answer(conn, requestId, {.error = "wrong_version"});
  if (getInt(m, "build").value_or(0) < moderation_.service().minBuild) return answer(conn, requestId, {.error = "update_required"});
  if (client->authenticating) return answer(conn, requestId, {.error = "login_pending"});
  login(conn, client, m);
}

// Steam takes its time to answer. Everyone else is served meanwhile, and this
// player may be gone by the time it does.
void Coordinator::login(const ConnPtr& conn, const ClientPtr& client, const json::object& m) {
  client->authenticating = true;
  conn->setIdleLimit(kAuthWindow);
  authenticator_->authenticate(m, [this, weak = std::weak_ptr(conn), client, requestId = getInt(m, "id"),
                                   from = Origin::of(m)](AuthResult who) {
    const auto c = weak.lock();
    if (!c || !c->isOpen()) return;
    client->authenticating = false;
    Reply reply = who.error.empty() ? finishLogin(c, *client, who, from) : Reply{.error = who.error};
    const bool failed = !reply.error.empty();
    answer(c, requestId, std::move(reply));
    ++(failed ? counts_.failedLogins : counts_.logins);
    if (!failed) return;
    c->setIdleLimit(kLoginWindow);
    if (++client->failedLogins >= kMaxFailedLogins) c->closeAfterFlush();
  });
}

Coordinator::Reply Coordinator::finishLogin(const ConnPtr& conn, Client& client, const AuthResult& who,
                                            Origin from) {
  const Profile* p = profiles_.findByIdentity(who.identity);
  if (p == nullptr && !who.mayCreate) return {.error = "bad_token"};
  if (const auto* ban = p != nullptr ? moderation_.banOf(p->id, std::time(nullptr)) : nullptr) return {.error = "banned", .body = about(*ban)};
  if (p == nullptr) p = &profiles_.create(who.name, who.identity);
  if (sessions_.isOutdated(p->id, from)) return {.error = "superseded"};
  client.account = p->id;
  client.unknown.reset();
  shareProfile(p->id);  // before the session opens, so it comes with the rest
  sessions_.open(p->id, conn, std::move(from));
  conn->setIdleLimit(LineConn::Limits{}.idle);
  conn->send(objects_.everythingFor(p->id));
  if (const auto& service = moderation_.service(); !service.notice.empty() || service.maintenanceAt != 0) conn->send(serviceNotice());
  if (const MatchRecord* match = servers_.matchOf(p->id)) {  // back to a match in progress
    conn->send(describeMatch(*match));
    if (match->state == MatchRecord::State::Running) conn->send(connectionInfo(*match, p->id));
  }
  json::object body{{"account", p->id}, {"name", p->name}};
  if (!who.newToken.empty()) body["token"] = who.newToken;  // shown once; only its hash is kept
  return {.body = std::move(body)};
}

// Watch another player's match. The match server has to agree first, because only
// it can make the ticket work.
void Coordinator::spectate(const ConnPtr& conn, AccountId account, const json::object& m) {
  const auto requestId = getInt(m, "id");
  const auto target = getInt(m, "account");
  const MatchRecord* match = target ? servers_.matchOf(*target) : nullptr;
  if (servers_.matchOf(account) != nullptr) return answer(conn, requestId, {.error = "in_match"});
  if (match == nullptr) return answer(conn, requestId, {.error = "not_in_match"});
  json::object body = address(*match);
  servers_.admitSpectator(*match, account, *target,
                          [weak = std::weak_ptr(conn), requestId, body = std::move(body)](
                              std::string_view error, const std::string& ticket) mutable {
                            const auto c = weak.lock();
                            if (!c) return;
                            if (!error.empty()) return answer(c, requestId, {.error = error});
                            body["ticket"] = ticket;
                            answer(c, requestId, {.body = std::move(body)});
                          });
}

Coordinator::Reply Coordinator::handle(AccountId account, std::string_view type, const json::object& m) {
  if (type == wire::CreateParty || type == wire::JoinParty || type == wire::LeaveParty || type == wire::KickFromParty)
    return handleParty(account, type, m);
  if (type == wire::CreateLobby || type == wire::JoinLobby || type == wire::LeaveLobby || type == wire::StartLobby)
    return handleLobby(account, type, m);
  if (type == wire::Ping) return {};
  if (type == wire::ReplayRequest) return replayPart(account, m);
  if (type == wire::ReportPlayer) return report(account, m);
  if (type == wire::MatchEndSeen) {
    forgetLastMatch(account, getString(m, "match", 64).value_or(""));
    return {};
  }
  if (type == wire::RegionsRequest) {
    json::array list;
    for (const auto& [region, free] : servers_.regions())
      list.push_back(json::object{{"region", region}, {"available", free > 0}});
    return {.body = {{"regions", std::move(list)}}};
  }
  if (type == wire::ProfileRequest) {
    const auto id = getInt(m, "account");
    const Profile* p = profiles_.find(id.value_or(account));
    if (p == nullptr) return {.error = "no_such_account"};
    return {.body = {{"profile", describeProfile(*p)}}};
  }
  if (type == wire::LeaderboardRequest) {
    json::array entries;
    for (const Profile* p : profiles_.leaders(static_cast<std::size_t>(getInt(m, "count", 1, 100).value_or(20))))
      entries.push_back(json::object{
          {"account", p->id}, {"name", p->name}, {"rating", p->rating}, {"rank", rankName(p->rating)}, {"games", p->games}});
    return {.body = {{"entries", std::move(entries)}}};
  }
  if (type == wire::CancelMatchmaking) {
    if (matchmaker_.ticketOf(account) == nullptr) return {.error = "not_queued"};
    leaveQueue(account);
    return {};
  }
  if (type == wire::MatchmakingRequest) {
    const auto region = getString(m, "region", 32);
    if (!region || !servers_.regions().contains(*region)) return {.error = "unknown_region"};
    if (inMaintenance()) return {.error = "maintenance"};
    std::vector<AccountId> members;
    if (const auto error = gather(account, members); !error.empty()) return {.error = error};
    long total = 0;
    for (AccountId id : members) total += profiles_.find(id)->rating;
    const std::string ticket = randomToken(8);
    matchmaker_.add({ticket, members, static_cast<int>(total / static_cast<long>(members.size())), *region, nowSeconds()});
    objects_.share("queue", ticket, {{"region", *region}, {"members", json::value_from(members)}}, asSet(members));
    return {};
  }
  return {.error = "unknown_message"};
}

// A replay comes in parts, so that a slow connection stays free for other things and a broken one
// does not lose what is there already. Only for those who played: it shows everyone's shop and oil.
Coordinator::Reply Coordinator::replayPart(AccountId account, const json::object& m) const {
  constexpr std::size_t kPart = 24 * 1024;
  const std::string matchId = getString(m, "match", 64).value_or("");
  const auto from = m.contains("from") ? getInt(m, "from") : std::optional<std::int64_t>(0);
  const auto& recent = profiles_.find(account)->recent;
  const bool played = std::any_of(recent.begin(), recent.end(), [&](const RecentMatch& r) { return r.match == matchId; });
  const auto size = played ? replays_.sizeOf(matchId) : std::nullopt;
  if (!size) return {.error = "no_such_replay"};
  const auto part = from ? replays_.read(matchId, *from, kPart) : std::nullopt;
  if (!part) return {.error = "no_such_replay"};
  return {.body = {{"match", matchId}, {"size", *size}, {"from", *from}, {"data", toBase64(*part)}}};
}

bool Coordinator::playedTogether(AccountId a, AccountId b, const std::string& matchId) const {
  const auto was = [&](AccountId id) {
    if (const MatchRecord* now = servers_.matchOf(id); now != nullptr && now->id == matchId) return true;
    const Profile* p = profiles_.find(id);
    return p != nullptr && std::any_of(p->recent.begin(), p->recent.end(), [&](const RecentMatch& r) { return r.match == matchId; });
  };
  return !matchId.empty() && was(a) && was(b);
}

// About someone from the same match, which operators can then watch.
Coordinator::Reply Coordinator::report(AccountId account, const json::object& m) {
  constexpr std::size_t kLongestText = 300;
  const auto about = getInt(m, "account");
  const std::string matchId = getString(m, "match", 64).value_or(""), reason = getString(m, "reason", 32).value_or("");
  const std::string text = getString(m, "text", kLongestText).value_or("");
  if (!about || *about == account || !Moderation::isReason(reason)) return {.error = "bad_request"};
  if (!playedTogether(account, *about, matchId)) return {.error = "not_a_member"};
  if (!moderation_.report({account, *about, matchId, reason, text, std::time(nullptr)})) return {.error = "too_many_reports"};
  return {};
}

Coordinator::Reply Coordinator::handleParty(AccountId account, std::string_view type, const json::object& m) {
  const Group* mine = parties_.of(account);
  if (type == wire::CreateParty || type == wire::JoinParty) {
    if (mine != nullptr) return {.error = "in_party"};
    if (const auto error = busy(account); !error.empty()) return {.error = error};
    if (type == wire::CreateParty) {
      shareParty(parties_.create({account}));
      return {};
    }
    const Group* party = parties_.find(getString(m, "code", 16).value_or(""));
    if (party == nullptr) return {.error = "no_such_party"};
    if (!parties_.fits(*party, 1)) return {.error = "party_full"};
    if (matchmaker_.ticketOf(party->leader()) != nullptr) return {.error = "party_queued"};
    parties_.add(party->code, {account});
    shareParty(*party);
    return {};
  }
  if (mine == nullptr) return {.error = "not_in_party"};
  if (type == wire::LeaveParty) {
    leaveParty(account);
    return {};
  }
  if (type == wire::KickFromParty) {
    const auto target = getInt(m, "account");
    if (mine->leader() != account) return {.error = "not_leader"};
    if (!target || *target == account || parties_.of(*target) != mine) return {.error = "not_a_member"};
    leaveParty(*target);
    return {};
  }
  return {.error = "unknown_message"};
}

Coordinator::Reply Coordinator::handleLobby(AccountId account, std::string_view type, const json::object& m) {
  if (type == wire::CreateLobby || type == wire::JoinLobby) {
    std::vector<AccountId> members;
    if (const auto error = gather(account, members); !error.empty()) return {.error = error};
    if (type == wire::CreateLobby) {
      const auto region = getString(m, "region", 32);
      if (!region || !servers_.regions().contains(*region)) return {.error = "unknown_region"};
      shareLobby(lobbies_.create(members, *region));
      return {};
    }
    const Group* lobby = lobbies_.find(getString(m, "code", 16).value_or(""));
    if (lobby == nullptr || lobby->matchmade) return {.error = "no_such_lobby"};
    if (lobby->state != Group::State::Open) return {.error = "lobby_started"};
    if (!lobbies_.fits(*lobby, members.size())) return {.error = "lobby_full"};
    lobbies_.add(lobby->code, members);
    shareLobby(*lobby);
    return {};
  }
  const Group* mine = lobbies_.of(account);
  if (mine == nullptr) return {.error = "not_in_lobby"};
  if (mine->state != Group::State::Open) return {.error = "in_match"};
  if (type == wire::LeaveLobby) {
    leaveLobby(account);
    return {};
  }
  if (type == wire::StartLobby) {
    if (mine->leader() != account) return {.error = "not_leader"};
    if (inMaintenance()) return {.error = "maintenance"};
    const auto regions = servers_.regions();
    if (const auto it = regions.find(mine->region); it == regions.end() || it->second == 0) return {.error = "no_servers"};
    startMatch(std::string(mine->code));
    return {};
  }
  return {.error = "unknown_message"};
}

// ---------------------------------------------------------------- groups

std::string_view Coordinator::busy(AccountId account) const {
  if (servers_.matchOf(account) != nullptr) return "in_match";
  if (matchmaker_.ticketOf(account) != nullptr) return "already_queued";
  if (lobbies_.of(account) != nullptr) return "in_lobby";
  return {};
}

std::string_view Coordinator::gather(AccountId account, std::vector<AccountId>& out) const {
  if (const auto error = busy(account); !error.empty()) return error;
  const Group* party = parties_.of(account);
  if (party == nullptr) {
    out = {account};
    return {};
  }
  if (party->leader() != account) return "not_leader";
  for (AccountId id : party->members)
    if (!busy(id).empty() || !sessions_.isOnline(id)) return "party_not_ready";
  out = party->members;
  return {};
}

void Coordinator::leaveParty(AccountId account) {
  leaveQueue(account);  // the ticket was for a party that no longer exists
  const Group after = parties_.remove(account);
  if (!after.code.empty()) shareParty(after);
}

void Coordinator::leaveLobby(AccountId account) {
  const Group* lobby = lobbies_.of(account);
  if (lobby == nullptr || lobby->state != Group::State::Open) return;  // once started, it lasts as long as the match
  const Group after = lobbies_.remove(account);
  if (!after.code.empty()) shareLobby(after);
}

void Coordinator::leaveQueue(AccountId account) {
  const QueueTicket* ticket = matchmaker_.ticketOf(account);
  if (ticket == nullptr) return;
  const std::string id = ticket->id;
  matchmaker_.remove(id);
  objects_.destroy("queue", id);
}

// ---------------------------------------------------------------- matches

// Every match goes through here, whether friends or the matchmaker filled the lobby.
void Coordinator::startMatch(const std::string& lobbyCode) {
  const Group& lobby = lobbies_.setState(lobbyCode, Group::State::Starting);
  shareLobby(lobby);
  const MatchRecord& match = servers_.create(lobby.members, lobby.region);
  lobbyOfMatch_[match.id] = lobbyCode;
  ++counts_.matchesStarted;
  for (AccountId account : lobby.members) sessions_.send(account, describeMatch(match));
  servers_.place(std::string(match.id));
}

void Coordinator::onRunning(const MatchRecord& match) {
  const auto lobby = lobbyOfMatch_.find(match.id);
  if (lobby != lobbyOfMatch_.end()) shareLobby(lobbies_.setState(lobby->second, Group::State::Playing));
  for (const auto& seat : match.seats) {
    // A match adopted after a restart of ours has no lobby any more, and players who
    // logged in before its server did have not heard of it yet.
    if (lobby == lobbyOfMatch_.end()) sessions_.send(seat.account, describeMatch(match));
    sessions_.send(seat.account, connectionInfo(match, seat.account));
  }
}

json::object Coordinator::describeMatch(const MatchRecord& match) const {
  std::vector<AccountId> accounts;
  for (const auto& seat : match.seats) accounts.push_back(seat.account);
  return {{"msg", wire::MatchFound}, {"match", match.id}, {"region", match.region}, {"players", describeMembers(accounts)}};
}

// Private to one player: the ticket is their way in.
json::object Coordinator::connectionInfo(const MatchRecord& match, AccountId account) const {
  std::string ticket;
  for (const auto& seat : match.seats)
    if (seat.account == account) ticket = seat.ticket;
  json::object info = address(match);
  info["msg"] = wire::ServerConnectionInfo;
  info["ticket"] = ticket;
  return info;
}

// Match servers make their certificates themselves. Players can trust them because they hear
// the fingerprint from us, whose certificate they have checked.
json::object Coordinator::address(const MatchRecord& match) const {
  json::object where{{"match", match.id}, {"host", match.host}, {"port", match.port}};
  if (tls_ && !match.fingerprint.empty()) where["fingerprint"] = match.fingerprint;
  return where;
}

void Coordinator::dissolve(const MatchRecord& match) {
  if (const auto it = lobbyOfMatch_.find(match.id); it != lobbyOfMatch_.end()) {
    lobbies_.disband(it->second);
    objects_.destroy("lobby", it->second);
    lobbyOfMatch_.erase(it);
  }
}

// Abandoned without touching ratings.
void Coordinator::onVoid(const MatchRecord& match, std::string_view reason) {
  ++counts_.voided[std::string(reason)];
  if (monitor_) voids_.push_back({unixMs(), std::string(reason)});
  profiles_.closeMatch(match.id, {}, std::time(nullptr));  // a late result must not count
  dissolve(match);
  for (const auto& seat : match.seats) {
    shareLastMatch(seat.account, match.id, {{"match", match.id}, {"reason", reason}});
    sessions_.send(seat.account, {{"msg", wire::MatchCancelled}, {"match", match.id}, {"reason", reason}});
  }
}

void Coordinator::onResult(const MatchRecord& match, const std::vector<Placement>& placements, std::string_view replay) {
  ++counts_.matchesFinished;
  if (!replay.empty()) replays_.put(match.id, replay);  // first, so that the profiles can say that it is there
  std::vector<AccountId> accounts;
  std::vector<Standing> standings;
  for (const auto& p : placements) {
    // Only people we put in this match, whatever the server says.
    const bool seated = std::any_of(match.seats.begin(), match.seats.end(),
                                    [&](const MatchSeat& s) { return s.account == p.account; });
    const Profile* profile = profiles_.find(p.account);
    if (!seated || profile == nullptr) continue;
    accounts.push_back(p.account);
    standings.push_back({profile->rating, p.place});
  }
  const auto deltas = ratingDeltas(standings);  // bots do not count
  std::vector<Reward> rewards;
  std::vector<ProfileStore::Change> changes;
  for (std::size_t i = 0; i < accounts.size(); ++i) {
    const int people = static_cast<int>(match.seats.size());
    rewards.push_back(rewardFor(standings[i].place, people, profiles_.find(accounts[i])->xp));
    changes.push_back({accounts[i], deltas[i], standings[i].place, rewards[i].xp, rewards[i].wax});
  }

  dissolve(match);
  if (!profiles_.closeMatch(match.id, changes, std::time(nullptr))) return;
  // Rating, rewards and progression are now saved, in one write. Tell the players.
  for (std::size_t i = 0; i < changes.size(); ++i) {
    const auto& c = changes[i];
    if (sessions_.exists(c.account)) shareProfile(c.account);
    if (const Group* party = parties_.of(c.account)) shareParty(*party);
    json::object news{{"match", match.id},
                      {"place", c.place},
                      {"rating", profiles_.find(c.account)->rating},
                      {"delta", c.delta},
                      {"rewards", json::object{{"xp", rewards[i].xp},
                                               {"wax", rewards[i].wax},
                                               {"levels_gained", rewards[i].levelsGained}}}};
    shareLastMatch(c.account, match.id, news);
    news["msg"] = wire::MatchRewards;
    sessions_.send(c.account, news);
  }
}

// ---------------------------------------------------------------- shared objects

json::object Coordinator::describeProfile(const Profile& p) const {
  json::array recent;
  for (const auto& r : p.recent)
    recent.push_back(json::object{{"match", r.match}, {"place", r.place}, {"delta", r.delta}, {"ended_at", r.endedAt}, {"replay", replays_.sizeOf(r.match).has_value()}});
  const AccountLevel progress = accountLevel(p.xp);
  return {{"account", p.id},
          {"name", p.name},
          {"rating", p.rating},
          {"rank", rankName(p.rating)},
          {"peak", p.peak},
          {"games", p.games},
          {"wins", p.wins},
          {"top_fours", p.topFours},
          {"level", progress.level},
          {"xp", progress.xp},
          {"xp_needed", progress.needed},
          {"wax", p.wax},
          {"recent", std::move(recent)}};
}

json::array Coordinator::describeMembers(const std::vector<AccountId>& members) const {
  json::array out;
  for (AccountId id : members) {
    const Profile* p = profiles_.find(id);
    out.push_back(json::object{{"account", id}, {"name", p->name}, {"rating", p->rating}, {"rank", rankName(p->rating)}});
  }
  return out;
}

void Coordinator::shareProfile(AccountId account) {
  objects_.share("profile", std::to_string(account), describeProfile(*profiles_.find(account)), {account});
}

// How their last match ended. The message about it can get lost, or find nobody at home;
// this stays among the player's objects until they confirm having seen it.
void Coordinator::shareLastMatch(AccountId account, const std::string& matchId, json::object how) {
  endings_.push_back({account, matchId, Clock::now() + kKeepEndings});
  lastMatch_[account] = matchId;
  objects_.share("last_match", std::to_string(account), std::move(how), {account});
}

void Coordinator::forgetLastMatch(AccountId account, std::string_view matchId) {
  const auto it = lastMatch_.find(account);
  if (it == lastMatch_.end() || it->second != matchId) return;
  lastMatch_.erase(it);
  objects_.destroy("last_match", std::to_string(account));
}

void Coordinator::shareParty(const Group& party) {
  if (party.members.empty()) return objects_.destroy("party", party.code);
  objects_.share("party", party.code,
                 {{"code", party.code}, {"leader", party.leader()}, {"members", describeMembers(party.members)}},
                 asSet(party.members));
}

void Coordinator::shareLobby(const Group& lobby) {
  if (lobby.members.empty()) return objects_.destroy("lobby", lobby.code);
  objects_.share("lobby", lobby.code,
                 {{"code", lobby.code},
                  {"region", lobby.region},
                  {"state", stateName(lobby.state)},
                  {"matchmade", lobby.matchmade},
                  {"leader", lobby.leader()},
                  {"members", describeMembers(lobby.members)}},
                 asSet(lobby.members));
}

// ---------------------------------------------------------------- housekeeping

bool Coordinator::inMaintenance() const {
  const std::int64_t from = moderation_.service().maintenanceAt;
  return from != 0 && from <= std::time(nullptr);
}

json::object Coordinator::serviceNotice() const {
  const auto& service = moderation_.service();
  return {{"msg", wire::ServiceNotice},
          {"text", service.notice},
          {"maintenance_in_s", service.maintenanceAt == 0 ? json::value(nullptr)
                                                          : json::value(std::max<std::int64_t>(0, service.maintenanceAt - std::time(nullptr)))}};
}

void Coordinator::tick() {
  // Matches that are running go on; nobody waits for one that would not start.
  if (const bool now = inMaintenance(); now != wasInMaintenance_) {
    wasInMaintenance_ = now;
    if (now) {
      for (AccountId account : matchmaker_.everyone()) leaveQueue(account);
      sessions_.sendToAll(serviceNotice());
      logLine("maintenance: no new matches from now on");
    }
  }
  // Someone whose connection is down keeps their place in the queue for a moment. But
  // no match starts with them, or seven others might wait for someone who has left.
  for (AccountId account : sessions_.offlineFor(Clock::now(), config_.queueGrace)) leaveQueue(account);
  const auto everyoneOnline = [this](const QueueTicket& ticket) {
    return std::all_of(ticket.members.begin(), ticket.members.end(), [this](AccountId a) { return sessions_.isOnline(a); });
  };
  // A region only draws from the queue while its servers have room; otherwise
  // players keep their place in line.
  for (const auto& [region, free] : servers_.regions())
    for (const auto& group : matchmaker_.poll(region, nowSeconds(), free, everyoneOnline)) {
      std::vector<AccountId> accounts;
      for (const auto& ticket : group) {
        accounts.insert(accounts.end(), ticket.members.begin(), ticket.members.end());
        objects_.destroy("queue", ticket.id);
      }
      const Group& lobby = lobbies_.createMatchmade(accounts, region);
      startMatch(std::string(lobby.code));
    }
  servers_.tick();
  for (AccountId account : sessions_.expire(Clock::now(), config_.sessionGrace)) {
    leaveLobby(account);
    leaveParty(account);
    objects_.destroy("profile", std::to_string(account));
  }
  for (; !endings_.empty() && endings_.front().keptUntil <= Clock::now(); endings_.pop_front())
    forgetLastMatch(endings_.front().account, endings_.front().match);

  if (Clock::now() >= tidyAt_) {
    replays_.tidy(std::time(nullptr));
    if (tls_) tls_->refresh();
    if (const auto backup = backup_.state(); !backup.trouble.empty()) logLine(backup.trouble, Level::Error);
    tidyAt_ = Clock::now() + std::chrono::minutes(1);
  }

  timer_.expires_after(kTick);
  timer_.async_wait([this](boost::system::error_code ec) {
    if (!ec) tick();
  });
}

}  // namespace wf
