#include "app/ClientDispatcher.h"
#include "app/Session.h"
#include "game/Lobby.h"
#include "game/Room.h"

namespace arena {

using namespace proto;

DispatchResult dispatchClientFrame(game::Lobby& lobby, const std::shared_ptr<Session>& s,
                                   MsgId id, const uint8_t* body, size_t len, std::string* err) {
    ByteReader r(body, len);
    auto bad = [&](const char* what) { if (err) *err = what; return DispatchResult::ProtocolError; };

    switch (id) {
        case MsgId::C2S_LoginReq: {
            LoginReq m;
            if (!decode(r, m)) return bad("bad LoginReq");
            lobby.handleLogin(s, std::move(m));
            return DispatchResult::Ok;
        }
        case MsgId::C2S_ReconnectReq: {
            ReconnectReq m;
            if (!decode(r, m)) return bad("bad ReconnectReq");
            lobby.handleReconnect(s, std::move(m));
            return DispatchResult::Ok;
        }
        default:
            break;
    }

    if (s->accountId() == 0) {
        if (id == MsgId::C2S_BattleInput) return DispatchResult::Ignored;   // stale inputs after a drop are normal
        return DispatchResult::NotLoggedIn;
    }

    switch (id) {
        case MsgId::C2S_LogoutReq:
            lobby.handleLogout(s);
            return DispatchResult::Ok;
        case MsgId::C2S_MatchReq: {
            MatchReq m;
            if (!decode(r, m)) return bad("bad MatchReq");
            lobby.handleMatch(s, m);
            return DispatchResult::Ok;
        }
        case MsgId::C2S_MatchCancel:
            lobby.handleMatchCancel(s);
            return DispatchResult::Ok;
        case MsgId::C2S_LeaveRoom:
            lobby.handleLeaveRoom(s);
            return DispatchResult::Ok;
        case MsgId::C2S_ReadyReq:
            lobby.handleReady(s);
            return DispatchResult::Ok;
        case MsgId::C2S_BattleInput: {
            BattleInputMsg m;
            if (!decode(r, m)) return bad("bad BattleInput");
            if (auto rm = s->room()) {                       // room runs in this process
                uint64_t aid = s->accountId();
                rm->strand()->post([rm, aid, m] { rm->handleInput(aid, m); });
                return DispatchResult::Ok;
            }
            auto route = s->remoteRoute();
            if (!route.first.empty()) {                      // room runs on a battle node
                lobby.forwardBattleFrame(s, route.first, id, body, len);
                return DispatchResult::Ok;
            }
            return DispatchResult::Ignored;                  // not in a room
        }
        default:
            if (err) *err = "unknown message id " + std::to_string((int)id);
            return DispatchResult::ProtocolError;
    }
}

} // namespace arena
