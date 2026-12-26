#include "matchserver/session_manager.hpp"

#include "matchserver/game_json.hpp"
#include "net/messages.hpp"

namespace wf {
namespace {
constexpr std::chrono::seconds kTicketWindow{20};  // on a mobile network the first message can take a while
constexpr std::chrono::minutes kKeepResults{3};

void answer(LineConn& conn, std::optional<std::int64_t> requestId, json::object message) {
  if (!message.contains("msg")) message["msg"] = wire::Ok;
  if (requestId) message["id"] = *requestId;
  conn.send(message);
}

}

MatchSessionManager::MatchSessionManager(asio::io_context& network, std::size_t maxClients, std::size_t maxUnknown,
                                         std::function<void()> onNoClients)
    : network_(network), maxClients_(maxClients), guard_(maxUnknown), onNoClients_(std::move(onNoClients)), catalog_(catalogJson()) {}

void MatchSessionManager::addMatch(const std::shared_ptr<MatchRunner>& match) {
  int seat = 0;
  for (const auto& s : match->seats()) tickets_[s.ticket] = {match, {.seat = seat++}};
}

void MatchSessionManager::removeMatch(const MatchRunner& match) {
  for (const auto& s : match.seats()) tickets_.erase(s.ticket);
  if (const auto it = spectatorTickets_.find(match.id()); it != spectatorTickets_.end()) {
    for (const auto& [account, ticket] : it->second) tickets_.erase(ticket);
    spectatorTickets_.erase(it);
  }
}

std::string_view MatchSessionManager::addSpectator(const std::shared_ptr<MatchRunner>& match, std::int64_t account,
                                                   int seat, const std::string& ticket, std::size_t limit) {
  auto& admitted = spectatorTickets_[match->id()];
  const auto earlier = admitted.find(account);
  if (earlier != admitted.end())
    tickets_.erase(earlier->second);
  else if (admitted.size() >= limit)
    return "spectators_full";
  admitted[account] = ticket;
  tickets_[ticket] = {match, {.seat = seat, .spectator = account}};
  return {};
}

void MatchSessionManager::expel(const std::shared_ptr<MatchRunner>& match, std::int64_t account) {
  for (const auto& s : match->seats())
    if (s.account == account) tickets_.erase(s.ticket);
  if (const auto it = spectatorTickets_.find(match->id()); it != spectatorTickets_.end())
    if (const auto ticket = it->second.find(account); ticket != it->second.end()) {
      tickets_.erase(ticket->second);
      it->second.erase(ticket);
    }
  match->expel(account);
}

void MatchSessionManager::accept(tcp::socket socket, const TlsServer& tls, bool encryptedOnly) {
  if (clients_ >= maxClients_) return;  // the socket closes as it goes out of scope
  auto pass = guard_.admit(socket);
  if (!pass) return;
  ++clients_;
  auto conn = std::make_shared<LineConn>(std::move(socket), LineConn::Limits{}, &tls, encryptedOnly);
  auto session = std::make_shared<Session>();
  session->unknown = std::move(pass);
  std::weak_ptr<LineConn> weak = conn;
  conn->start(
      [this, weak, session](const json::object& m) {
        if (const auto c = weak.lock()) onMessage(c, *session, m);
      },
      [this, session] {
        session->unknown.reset();
        if (const auto match = session->place.match.lock()) match->leave(session->place.who, session->link);
        if (--clients_ == 0) onNoClients_();
      });
  conn->setIdleLimit(kTicketWindow);
}

void MatchSessionManager::keepResult(const MatchRunner& match, const MatchRunner::Outcome& outcome) {
  const auto now = Clock::now();
  std::erase_if(farewells_, [&](const auto& entry) { return entry.second.until <= now; });
  for (std::size_t seat = 0; seat < match.seats().size(); ++seat)
    farewells_[match.seats()[seat].ticket] = {match.id(), outcome.lastMessage, outcome.roundResults[seat], now + kKeepResults};
}

// The first message has to show a ticket. JoinMatch and ReconnectRequest differ only in
// that the latter can say how much of the match its sender has seen.
void MatchSessionManager::enter(const std::shared_ptr<LineConn>& conn, Session& session, const json::object& m) {
  const auto requestId = getInt(m, "id");
  const auto refuse = [&](std::string_view code) {
    answer(*conn, requestId, errorMessage(code));
    conn->closeAfterFlush();
  };
  const std::string type = getString(m, "msg", 32).value_or("");
  if (type != wire::JoinMatch && type != wire::ReconnectRequest) return refuse("join_first");
  if (getInt(m, "version") != wire::kProtocolVersion) return refuse("wrong_version");

  const std::string ticket = getString(m, "ticket", 128).value_or("");
  if (const auto late = farewells_.find(ticket); late != farewells_.end() && late->second.until > Clock::now()) {
    answer(*conn, requestId, {{"match", late->second.match}, {"over", true}});
    if (const auto lastSeq = type == wire::ReconnectRequest ? getInt(m, "last_seq") : std::nullopt)
      for (const auto& [seq, line] : late->second.roundResults)
        if (seq > *lastSeq) conn->sendLine(line);
    conn->sendLine(late->second.lastMessage);
    return conn->closeAfterFlush();
  }
  const auto it = tickets_.find(ticket);
  const auto match = it == tickets_.end() ? nullptr : it->second.match.lock();
  if (!match) return refuse("bad_ticket");
  session.place = it->second;
  session.place.who.from = Origin::of(m);
  session.link = std::make_shared<PlayerLink>(network_, conn);
  session.unknown.reset();
  conn->setIdleLimit(LineConn::Limits{}.idle);
  match->join(session.place.who, session.link, requestId,
              type == wire::ReconnectRequest ? getInt(m, "last_seq") : std::nullopt);
}

void MatchSessionManager::onMessage(const std::shared_ptr<LineConn>& conn, Session& session, const json::object& m) {
  if (!session.link) return enter(conn, session, m);
  const auto requestId = getInt(m, "id");  // echoed so clients can pair replies
  const std::string type = getString(m, "msg", 32).value_or("");
  if (type == wire::Ping) return answer(*conn, requestId, {});
  if (type == wire::CatalogRequest) return answer(*conn, requestId, catalogIfNew(catalog_, m));
  auto parsed = parseCommand(type, m);
  if (const auto* error = std::get_if<std::string_view>(&parsed)) return answer(*conn, requestId, errorMessage(*error));
  if (const auto match = session.place.match.lock())
    match->submit(session.place.who, session.link, std::move(std::get<Command>(parsed)), requestId);
  else
    answer(*conn, requestId, errorMessage("match_over"));
}

}  // namespace wf
