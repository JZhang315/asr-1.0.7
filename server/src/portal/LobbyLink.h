// LobbyLink.h - GameLink on top of the Lobby. Every method posts to the lobby
// strand; presence() waits for the answer and is only called from portal threads.
#pragma once

#include "portal/PortalService.h"

namespace arena::game { class Lobby; }

namespace arena::portal {

class LobbyLink final : public GameLink {
public:
    explicit LobbyLink(game::Lobby& lobby) : lobby_(lobby) {}
    void notifyReward(uint64_t accountId, const proto::RewardNoticeMsg& m) override;
    void kickAccount(uint64_t accountId, const std::string& reason) override;
    std::vector<std::string> presence(const std::vector<uint64_t>& ids) override;

private:
    game::Lobby& lobby_;
};

} // namespace arena::portal
