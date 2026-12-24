// Stats.h - lock-free counters read by the dashboard.
#pragma once

#include <atomic>
#include <cstdint>

namespace arena {

struct Stats {
    static Stats& instance() { static Stats s; return s; }

    std::atomic<int64_t> startedAtMs{0};

    // network
    std::atomic<int64_t> connectionsCurrent{0};
    std::atomic<int64_t> connectionsAccepted{0};
    std::atomic<int64_t> connectionsRejected{0};
    std::atomic<int64_t> tlsHandshakesOk{0};
    std::atomic<int64_t> tlsHandshakesFailed{0};
    std::atomic<int64_t> bytesIn{0};
    std::atomic<int64_t> bytesOut{0};
    std::atomic<int64_t> messagesIn{0};
    std::atomic<int64_t> messagesOut{0};
    std::atomic<int64_t> protocolErrors{0};
    std::atomic<int64_t> timeouts{0};
    std::atomic<int64_t> sendBufferOverflows{0};

    // lobby
    std::atomic<int64_t> loginsOk{0};
    std::atomic<int64_t> loginsFailed{0};
    std::atomic<int64_t> reconnectsOk{0};
    std::atomic<int64_t> reconnectsFailed{0};
    std::atomic<int64_t> playersOnline{0};
    std::atomic<int64_t> playersInLobby{0};
    std::atomic<int64_t> playersMatching{0};
    std::atomic<int64_t> playersInBattle{0};
    std::atomic<int64_t> playersDisconnectedInBattle{0};
    std::atomic<int64_t> accountsTotal{0};

    // rooms
    std::atomic<int64_t> roomsActive{0};
    std::atomic<int64_t> battlesStarted{0};
    std::atomic<int64_t> battlesFinished{0};
    std::atomic<int64_t> ticksTotal{0};
    std::atomic<int64_t> tickTimeUsTotal{0};   // accumulated tick duration for avg
    std::atomic<int64_t> tickTimeUsMax{0};

    // storage layer
    std::atomic<int64_t> dbQueries{0};
    std::atomic<int64_t> dbErrors{0};
    std::atomic<int64_t> dbReconnects{0};
    std::atomic<int64_t> dbTimeUsTotal{0};

    // mesh (node-to-node links)
    std::atomic<int64_t> meshPeers{0};
    std::atomic<int64_t> meshFramesIn{0};
    std::atomic<int64_t> meshFramesOut{0};
    std::atomic<int64_t> meshLinkDrops{0};

    // http
    std::atomic<int64_t> httpRequests{0};

    // lobby snapshots refreshed once a second (read by /api/metrics); -1 = unknown
    std::atomic<int64_t> rttAvgMs{-1};
    std::atomic<int64_t> rttMaxMs{-1};
    std::atomic<int64_t> dbPending{0};
    std::atomic<int64_t> registrySessions{0};
    std::atomic<int64_t> registryConnected{0};
    std::atomic<int64_t> queue2{0};
    std::atomic<int64_t> queue4{0};
    std::atomic<int64_t> queue8{0};
    std::atomic<int64_t> loginsInFlight{0};
};

inline void statMax(std::atomic<int64_t>& a, int64_t v) {
    int64_t cur = a.load();
    while (v > cur && !a.compare_exchange_weak(cur, v)) {}
}

} // namespace arena
