// AccountStore.h - "login manage": persistent accounts with salted password
// hashes and lifetime statistics. Only ever touched from the lobby strand, so
// it needs no locking. Storage is a plain TSV file so it works everywhere and
// can be replaced by a real database behind the same interface.
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace arena::game {

struct Account {
    uint64_t id = 0;
    std::string username;
    std::string salt;
    std::string passHash;
    uint32_t wins = 0, losses = 0, kills = 0, deaths = 0, battles = 0;
    int64_t createdMs = 0;
    int64_t lastLoginMs = 0;
};

class AccountStore {
public:
    // Loads <dir>/accounts.tsv (created on first save). Creates dir if needed.
    bool load(const std::string& dir, std::string* err);
    bool save(std::string* err);
    bool saveIfDirty(std::string* err);

    Account* find(const std::string& username);
    Account* findById(uint64_t id);
    Account* create(const std::string& username, const std::string& password);
    // Insert a record whose salt/hash were already computed (used by the repository layer).
    Account* createWithHash(const std::string& username, const std::string& salt, const std::string& passHash, int64_t createdMs);
    bool verifyPassword(const Account& a, const std::string& password) const;

    void markDirty() { dirty_ = true; }
    bool dirty() const { return dirty_; }
    size_t count() const { return byId_.size(); }
    const std::unordered_map<uint64_t, Account>& all() const { return byId_; }
    const std::string& path() const { return path_; }

    // 1..24 chars of [A-Za-z0-9_.-]
    static bool validUsername(const std::string& name);

private:
    std::string path_;
    std::unordered_map<std::string, uint64_t> byName_;
    std::unordered_map<uint64_t, Account> byId_;
    uint64_t nextId_ = 1;
    bool dirty_ = false;
};

} // namespace arena::game
