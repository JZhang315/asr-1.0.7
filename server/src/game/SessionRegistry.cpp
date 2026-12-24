#include "game/SessionRegistry.h"
#include "core/Platform.h"

#include <sstream>

namespace arena::game {

SessionRegistry::SessionRegistry(db::AccountRepository& repo, std::string lobbyNodeId)
    : repo_(repo), lobbyNodeId_(std::move(lobbyNodeId)) {}

void SessionRegistry::upsert(const SessionLocation& in) {
    SessionLocation loc = in;
    loc.updatedMs = platform::wallClockMs();
    map_[loc.accountId] = loc;
    db::SessionRow row;
    row.accountId = loc.accountId;
    row.username = loc.name;
    row.lobbyNode = lobbyNodeId_;
    row.ownerNode = loc.ownerNode;
    row.connId = loc.connId;
    row.token = loc.token;
    row.state = (uint8_t)loc.state;
    row.roomId = loc.roomId;
    row.battleNode = loc.battleNode;
    row.connected = loc.connected;
    row.updatedMs = loc.updatedMs;
    repo_.upsertSession(row);
    ++writes_;
}

void SessionRegistry::remove(uint64_t accountId) {
    if (map_.erase(accountId)) {
        repo_.removeSession(accountId);
        ++writes_;
    }
}

const SessionLocation* SessionRegistry::find(uint64_t accountId) const {
    auto it = map_.find(accountId);
    return it == map_.end() ? nullptr : &it->second;
}

size_t SessionRegistry::connectedCount() const {
    size_t n = 0;
    for (auto& kv : map_) if (kv.second.connected) ++n;
    return n;
}

void SessionRegistry::forEach(const std::function<void(const SessionLocation&)>& fn) const {
    for (auto& kv : map_) fn(kv.second);
}

void SessionRegistry::load(int64_t maxAgeMs, Executor& replyTo, std::function<void(std::vector<SessionLocation>)> cb) {
    int64_t since = platform::wallClockMs() - maxAgeMs;
    repo_.loadSessions(lobbyNodeId_, since, replyTo, [cb](bool ok, std::vector<db::SessionRow> rows) {
        std::vector<SessionLocation> out;
        if (ok) {
            for (auto& r : rows) {
                SessionLocation l;
                l.accountId = r.accountId; l.name = r.username; l.ownerNode = r.ownerNode; l.connId = r.connId; l.token = r.token;
                l.state = (proto::PlayerState)r.state; l.roomId = r.roomId; l.battleNode = r.battleNode; l.connected = r.connected; l.updatedMs = r.updatedMs;
                out.push_back(std::move(l));
            }
        }
        cb(std::move(out));
    });
}

std::string SessionRegistry::json(size_t limit) const {
    std::ostringstream o;
    o << "[";
    size_t n = 0;
    for (auto& kv : map_) {
        if (n >= limit) break;
        const auto& l = kv.second;
        o << (n ? "," : "") << "{\"accountId\":" << l.accountId << ",\"name\":\"" << l.name << "\",\"owner\":\"" << l.ownerNode
          << "\",\"connId\":" << l.connId << ",\"state\":" << (int)l.state << ",\"roomId\":" << l.roomId
          << ",\"battleNode\":\"" << l.battleNode << "\",\"connected\":" << (l.connected ? "true" : "false") << ",\"updatedMs\":" << l.updatedMs << "}";
        ++n;
    }
    o << "]";
    return o.str();
}

} // namespace arena::game
