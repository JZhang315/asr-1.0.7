#include "game/AccountStore.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Random.h"
#include "core/Sha256.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace arena::game {

namespace fs = std::filesystem;

bool AccountStore::validUsername(const std::string& name) {
    if (name.empty() || name.size() > 24) return false;
    for (unsigned char c : name) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
        if (!ok) return false;
    }
    return true;
}

bool AccountStore::load(const std::string& dir, std::string* err) {
    std::error_code ec;
    if (!dir.empty()) fs::create_directories(dir, ec);
    path_ = (fs::path(dir) / "accounts.tsv").string();
    byName_.clear();
    byId_.clear();
    nextId_ = 1;
    std::ifstream in(path_);
    if (!in) return true;   // first run
    std::string line;
    size_t lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        Account a;
        std::string field;
        std::vector<std::string> f;
        while (std::getline(ss, field, '\t')) f.push_back(field);
        if (f.size() < 4) {
            if (err) *err = path_ + ":" + std::to_string(lineNo) + ": malformed line";
            continue;
        }
        try {
            a.id = std::stoull(f[0]);
            a.username = f[1];
            a.salt = f[2];
            a.passHash = f[3];
            if (f.size() > 4) a.wins = (uint32_t)std::stoul(f[4]);
            if (f.size() > 5) a.losses = (uint32_t)std::stoul(f[5]);
            if (f.size() > 6) a.kills = (uint32_t)std::stoul(f[6]);
            if (f.size() > 7) a.deaths = (uint32_t)std::stoul(f[7]);
            if (f.size() > 8) a.battles = (uint32_t)std::stoul(f[8]);
            if (f.size() > 9) a.createdMs = std::stoll(f[9]);
            if (f.size() > 10) a.lastLoginMs = std::stoll(f[10]);
        } catch (...) {
            if (err) *err = path_ + ":" + std::to_string(lineNo) + ": bad number";
            continue;
        }
        if (a.id >= nextId_) nextId_ = a.id + 1;
        byName_[a.username] = a.id;
        byId_[a.id] = std::move(a);
    }
    LOG_INFO() << "loaded " << byId_.size() << " accounts from " << path_;
    return true;
}

bool AccountStore::save(std::string* err) {
    if (path_.empty()) return false;
    std::string tmp = path_ + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) {
            if (err) *err = "cannot write " + tmp;
            return false;
        }
        out << "# id\tusername\tsalt\thash\twins\tlosses\tkills\tdeaths\tbattles\tcreatedMs\tlastLoginMs\n";
        for (const auto& kv : byId_) {
            const Account& a = kv.second;
            out << a.id << '\t' << a.username << '\t' << a.salt << '\t' << a.passHash << '\t'
                << a.wins << '\t' << a.losses << '\t' << a.kills << '\t' << a.deaths << '\t' << a.battles << '\t'
                << a.createdMs << '\t' << a.lastLoginMs << '\n';
        }
    }
    std::error_code ec;
    fs::rename(tmp, path_, ec);
    if (ec) {
        // Windows cannot rename over an open/existing file in some cases: fall back to copy.
        fs::copy_file(tmp, path_, fs::copy_options::overwrite_existing, ec);
        fs::remove(tmp);
        if (ec) {
            if (err) *err = "cannot replace " + path_ + ": " + ec.message();
            return false;
        }
    }
    dirty_ = false;
    return true;
}

bool AccountStore::saveIfDirty(std::string* err) {
    if (!dirty_) return true;
    return save(err);
}

Account* AccountStore::find(const std::string& username) {
    auto it = byName_.find(username);
    if (it == byName_.end()) return nullptr;
    auto jt = byId_.find(it->second);
    return jt == byId_.end() ? nullptr : &jt->second;
}

Account* AccountStore::findById(uint64_t id) {
    auto it = byId_.find(id);
    return it == byId_.end() ? nullptr : &it->second;
}

Account* AccountStore::create(const std::string& username, const std::string& password) {
    std::string salt = randomToken().substr(0, 16);
    return createWithHash(username, salt, hashPassword(password, salt), platform::wallClockMs());
}

Account* AccountStore::createWithHash(const std::string& username, const std::string& salt, const std::string& passHash, int64_t createdMs) {
    if (find(username)) return nullptr;
    Account a;
    a.id = nextId_++;
    a.username = username;
    a.salt = salt;
    a.passHash = passHash;
    a.createdMs = createdMs;
    byName_[username] = a.id;
    auto& ref = byId_[a.id];
    ref = std::move(a);
    dirty_ = true;
    return &ref;
}

bool AccountStore::verifyPassword(const Account& a, const std::string& password) const {
    std::string h = hashPassword(password, a.salt);
    // constant-time compare
    if (h.size() != a.passHash.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < h.size(); ++i) diff |= (unsigned char)(h[i] ^ a.passHash[i]);
    return diff == 0;
}

} // namespace arena::game
