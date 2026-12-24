// PlayerServices.h - what the game management layer tells the player portal
// (server/src/portal) and asks from it. The lobby works without one.
// Every call is made on the lobby strand and must return without blocking.
#pragma once

#include "db/AccountRepository.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace arena { class Session; }

namespace arena::game {

struct PlayerBattleResult {
    uint64_t accountId = 0;
    std::string name;                // empty when the player is no longer online
    bool won = false;
    bool humanOpponent = false;      // somebody other than bots was on the other team
    uint16_t kills = 0, deaths = 0;
};

class PlayerServices {
public:
    virtual ~PlayerServices() = default;
    // False for a banned account. Asked after the password or token was verified.
    virtual bool loginAllowed(uint64_t accountId) = 0;
    // LoginRes(Ok) (freshLogin) or ReconnectRes(Ok) was just sent on this session.
    virtual void onPlayerOnline(uint64_t accountId, const std::string& name, bool freshLogin, const std::shared_ptr<Session>& s) = 0;
    // A battle with recorded statistics ended.
    virtual void onBattleFinished(uint32_t roomId, int64_t startedMs, std::vector<PlayerBattleResult> players) = 0;
};

// Shared by both places that finish a room: the players whose statistics were updated, with
// whether they faced a human.
std::vector<PlayerBattleResult> battleResults(const db::BattleRecord& rec, const std::vector<db::BattleStatsDelta>& deltas);

} // namespace arena::game
