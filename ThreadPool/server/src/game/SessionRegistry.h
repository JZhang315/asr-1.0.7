// SessionRegistry.h - the distributed session registry as seen by the lobby.
// Authoritative copy in memory (lobby strand), mirrored write-behind to the
// storage layer so that (a) operators can see where every account is
// (gateway, connection, battle node), and (b) after a lobby restart the rows
// are reloaded and clients can resume with their tokens instead of logging in.
#pragma once

#include "core/Executor.h"
#include "db/AccountRepository.h"
#include "proto/MsgId.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace arena::game {

struct SessionLocation {
    uint64_t accountId = 0;
    std::string name;
    std::string ownerNode;     // gateway id, empty = this lobby's own socket
    uint64_t connId = 0;
    std::string token;
    proto::PlayerState state = proto::PlayerState::Offline;
    uint32_t roomId = 0;
    std::string battleNode;
    bool connected = false;
    int64_t updatedMs = 0;     // wall clock
};

class SessionRegistry {
public:
    SessionRegistry(db::AccountRepository& repo, std::string lobbyNodeId);

    // lobby strand
    void upsert(const SessionLocation& loc);
    void remove(uint64_t accountId);
    const SessionLocation* find(uint64_t accountId) const;
    size_t size() const { return map_.size(); }
    size_t connectedCount() const;
    void forEach(const std::function<void(const SessionLocation&)>& fn) const;
    std::string json(size_t limit) const;

    // Reload rows written by a previous incarnation of this lobby node that are
    // younger than `maxAgeMs`. Callback runs on `replyTo`.
    void load(int64_t maxAgeMs, Executor& replyTo, std::function<void(std::vector<SessionLocation>)> cb);

    uint64_t writes() const { return writes_; }
    const std::string& lobbyNodeId() const { return lobbyNodeId_; }

private:
    db::AccountRepository& repo_;
    std::string lobbyNodeId_;
    std::unordered_map<uint64_t, SessionLocation> map_;
    uint64_t writes_ = 0;
};

} // namespace arena::game
