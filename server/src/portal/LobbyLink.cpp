#include "portal/LobbyLink.h"
#include "app/Session.h"
#include "game/Lobby.h"

#include <chrono>
#include <future>

namespace arena::portal {

void LobbyLink::notifyReward(uint64_t accountId, const proto::RewardNoticeMsg& m) {
    game::Lobby* lobby = &lobby_;
    lobby_.strand()->post([lobby, accountId, m] {
        auto p = lobby->logins().find(accountId);
        if (p && p->session) p->session->sendMsg(m);
    });
}

void LobbyLink::kickAccount(uint64_t accountId, const std::string& reason) {
    game::Lobby* lobby = &lobby_;
    lobby_.strand()->post([lobby, accountId, reason] { lobby->logins().expel(accountId, proto::KickReason::Admin, reason); });
}

std::vector<std::string> LobbyLink::presence(const std::vector<uint64_t>& ids) {
    auto promise = std::make_shared<std::promise<std::vector<std::string>>>();
    auto result = promise->get_future();
    game::Lobby* lobby = &lobby_;
    lobby_.strand()->post([lobby, ids, promise] {
        std::vector<std::string> out;
        for (uint64_t id : ids) {
            auto p = lobby->logins().find(id);
            if (!p || !p->connected) { out.push_back("offline"); continue; }
            switch (p->state) {
                case proto::PlayerState::Matching: out.push_back("matching"); break;
                case proto::PlayerState::InRoom:   out.push_back("in_room"); break;
                case proto::PlayerState::InBattle: out.push_back("in_battle"); break;
                default:                           out.push_back("lobby"); break;
            }
        }
        promise->set_value(std::move(out));
    });
    if (result.wait_for(std::chrono::seconds(5)) != std::future_status::ready) return std::vector<std::string>(ids.size(), "offline");
    return result.get();
}

} // namespace arena::portal
