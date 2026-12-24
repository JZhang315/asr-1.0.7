#include "db/FileAccountRepository.h"
#include "core/Logger.h"

#include <algorithm>
#include <cctype>

namespace arena::db {

FileAccountRepository::FileAccountRepository(std::string dataDir) : dataDir_(std::move(dataDir)) {}

bool FileAccountRepository::start(std::string* err) {
    return store_.load(dataDir_, err);
}

void FileAccountRepository::stop() {
    std::string err;
    if (!store_.saveIfDirty(&err)) { LOG_ERROR() << "saving accounts failed: " << err; }
}

AccountRecord FileAccountRepository::toRecord(const game::Account& a) {
    AccountRecord r;
    r.id = a.id; r.username = a.username; r.salt = a.salt; r.passHash = a.passHash;
    r.wins = a.wins; r.losses = a.losses; r.kills = a.kills; r.deaths = a.deaths; r.battles = a.battles;
    r.createdMs = a.createdMs; r.lastLoginMs = a.lastLoginMs;
    return r;
}

void FileAccountRepository::findByName(const std::string& username, Executor& replyTo, FindCallback cb) {
    std::optional<AccountRecord> rec;
    if (game::Account* a = store_.find(username)) rec = toRecord(*a);
    replyTo.submit([cb = std::move(cb), rec = std::move(rec)] { cb(true, rec); });
}

void FileAccountRepository::create(const AccountRecord& in, Executor& replyTo, FindCallback cb) {
    std::optional<AccountRecord> rec;
    if (game::Account* a = store_.createWithHash(in.username, in.salt, in.passHash, in.createdMs)) rec = toRecord(*a);
    replyTo.submit([cb = std::move(cb), rec = std::move(rec)] { cb(true, rec); });
}

void FileAccountRepository::findById(uint64_t accountId, Executor& replyTo, FindCallback cb) {
    std::optional<AccountRecord> rec;
    if (game::Account* a = store_.findById(accountId)) rec = toRecord(*a);
    replyTo.submit([cb = std::move(cb), rec = std::move(rec)] { cb(true, rec); });
}

void FileAccountRepository::list(const AccountQuery& query, Executor& replyTo, ListCallback cb) {
    auto lower = [](std::string s) { for (auto& ch : s) ch = (char)std::tolower((unsigned char)ch); return s; };
    const std::string needle = lower(query.nameContains);
    std::vector<const game::Account*> hit;
    for (const auto& kv : store_.all()) {
        if (!needle.empty() && lower(kv.second.username).find(needle) == std::string::npos) continue;
        if (query.onlyIds && std::find(query.onlyIds->begin(), query.onlyIds->end(), kv.first) == query.onlyIds->end()) continue;
        hit.push_back(&kv.second);
    }
    std::sort(hit.begin(), hit.end(), [](const game::Account* a, const game::Account* b) { return a->id < b->id; });
    std::vector<AccountRecord> rows;
    const int64_t total = (int64_t)hit.size();
    for (int64_t i = query.offset; i < total && i < query.offset + query.limit; ++i) rows.push_back(toRecord(*hit[(size_t)i]));
    replyTo.submit([cb = std::move(cb), rows = std::move(rows), total] { cb(true, rows, total); });
}

void FileAccountRepository::updatePassword(uint64_t accountId, const std::string& salt, const std::string& passHash, Executor& replyTo, DoneCallback cb) {
    game::Account* a = store_.findById(accountId);
    if (a) {
        a->salt = salt;
        a->passHash = passHash;
        store_.markDirty();
        saveIfDirty();                   // a changed password must not be lost to a crash before the next periodic save
    }
    replyTo.submit([cb = std::move(cb), ok = a != nullptr] { cb(ok); });
}

void FileAccountRepository::touchLogin(uint64_t accountId, int64_t whenMs) {
    if (game::Account* a = store_.findById(accountId)) {
        a->lastLoginMs = whenMs;
        store_.markDirty();
    }
}

void FileAccountRepository::applyBattleResult(const std::vector<BattleStatsDelta>& deltas) {
    for (const auto& d : deltas) {
        game::Account* a = store_.findById(d.accountId);
        if (!a) continue;
        a->battles++;
        if (d.counted) { if (d.won) a->wins++; else a->losses++; }
        a->kills += d.kills;
        a->deaths += d.deaths;
        store_.markDirty();
    }
}

void FileAccountRepository::recordBattle(const BattleRecord&) {
    // The file backend keeps per-account totals only; battle history needs MySQL.
}

void FileAccountRepository::saveIfDirty() {
    std::string err;
    if (!store_.saveIfDirty(&err)) {
        errors_.fetch_add(1);
        LOG_ERROR() << "saving accounts failed: " << err;
    }
}

} // namespace arena::db
