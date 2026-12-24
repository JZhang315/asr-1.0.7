// Matchmaker.h - queues per room size, team allocation and bot fill. Pure
// logic (no sessions, no threads) so it is unit-testable; the Lobby drives it
// on the lobby strand.
#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <vector>

namespace arena::game {

struct MatchGroup {
    uint8_t size = 0;
    std::vector<uint64_t> accountIds;   // humans, in slot order
    int bots = 0;                       // remaining slots to fill with bots
};

class Matchmaker {
public:
    explicit Matchmaker(int botFillSec = 0) : botFillSec_(botFillSec) {}

    static bool validSize(uint8_t size) { return size == 2 || size == 4 || size == 8; }
    // Slots alternate teams: 0,2,4,6 -> team 0 ; 1,3,5,7 -> team 1.
    static uint8_t teamForSlot(uint8_t slot) { return slot % 2; }

    void enqueue(uint64_t accountId, uint8_t size, int64_t nowMs);
    bool remove(uint64_t accountId);               // from whichever queue holds it
    bool contains(uint64_t accountId) const;

    // Forms as many full groups as possible, then (if botFillSec > 0) one
    // bot-filled group per size for players that waited long enough.
    // `stillWaiting` lets the caller reject ids whose player is gone.
    std::vector<MatchGroup> run(int64_t nowMs, const std::function<bool(uint64_t)>& stillWaiting);

    size_t queued(uint8_t size) const;
    size_t queuedTotal() const;
    int botFillSec() const { return botFillSec_; }

private:
    struct Entry { uint64_t accountId; int64_t queuedAtMs; };
    std::map<uint8_t, std::deque<Entry>> queues_;
    int botFillSec_;
};

} // namespace arena::game
