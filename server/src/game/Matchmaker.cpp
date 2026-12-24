#include "game/Matchmaker.h"

#include <algorithm>

namespace arena::game {

void Matchmaker::enqueue(uint64_t accountId, uint8_t size, int64_t nowMs) {
    remove(accountId);
    queues_[size].push_back(Entry{accountId, nowMs});
}

bool Matchmaker::remove(uint64_t accountId) {
    bool removed = false;
    for (auto& kv : queues_) {
        auto& q = kv.second;
        auto before = q.size();
        q.erase(std::remove_if(q.begin(), q.end(), [&](const Entry& e) { return e.accountId == accountId; }), q.end());
        removed = removed || q.size() != before;
    }
    return removed;
}

bool Matchmaker::contains(uint64_t accountId) const {
    for (const auto& kv : queues_)
        for (const auto& e : kv.second) if (e.accountId == accountId) return true;
    return false;
}

size_t Matchmaker::queued(uint8_t size) const {
    auto it = queues_.find(size);
    return it == queues_.end() ? 0 : it->second.size();
}

size_t Matchmaker::queuedTotal() const {
    size_t n = 0;
    for (const auto& kv : queues_) n += kv.second.size();
    return n;
}

std::vector<MatchGroup> Matchmaker::run(int64_t nowMs, const std::function<bool(uint64_t)>& stillWaiting) {
    std::vector<MatchGroup> groups;
    for (auto& kv : queues_) {
        uint8_t size = kv.first;
        auto& q = kv.second;
        // drop stale entries first so a vanished player never blocks a group
        q.erase(std::remove_if(q.begin(), q.end(), [&](const Entry& e) { return !stillWaiting(e.accountId); }), q.end());

        while (q.size() >= size) {
            MatchGroup g;
            g.size = size;
            for (int i = 0; i < size; ++i) {
                g.accountIds.push_back(q.front().accountId);
                q.pop_front();
            }
            groups.push_back(std::move(g));
        }
        if (botFillSec_ > 0 && !q.empty() && nowMs - q.front().queuedAtMs >= (int64_t)botFillSec_ * 1000) {
            MatchGroup g;
            g.size = size;
            while (!q.empty() && (int)g.accountIds.size() < size) {
                g.accountIds.push_back(q.front().accountId);
                q.pop_front();
            }
            g.bots = size - (int)g.accountIds.size();
            groups.push_back(std::move(g));
        }
    }
    return groups;
}

} // namespace arena::game
