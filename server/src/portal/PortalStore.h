// PortalStore.h - storage of the player portal. Calls are synchronous and
// thread-safe; they are only made from the portal's own worker threads, never
// from the lobby strand or an I/O loop. Two backends, chosen by `db_type`:
//   FilePortalStore    in memory + files under <data_dir>/portal (development, offline)
//   MySqlPortalStore   portal_* tables next to the game's own tables
// Every method returns false on a storage error (already logged). "Not found"
// is not an error: the record is returned with id 0, or `found` is false.
#pragma once

#include "portal/PortalTypes.h"

#include <memory>
#include <string>
#include <vector>

namespace arena { struct ServerSettings; }

namespace arena::portal {

struct Page { int64_t offset = 0; int64_t limit = 20; };

// A set of changes that is applied completely or not at all.
struct Commit {
    uint64_t accountId = 0;
    std::string username;                   // refreshed in the profile when not empty
    bool dailyChanged = false;              // write lastLoginDay / streak / bestStreak below
    int64_t lastLoginDay = -1;
    uint32_t streak = 0, bestStreak = 0;
    std::optional<LoginRow> login;          // also counts the login in the profile
    std::optional<BattleRow> battle;        // ignored when this battle is already recorded
    std::vector<RewardRow> rewards;         // in/out: id, balance and granted are filled in
};

enum class ProfileFilter { Banned, Admins };

class PortalStore {
public:
    virtual ~PortalStore() = default;
    virtual bool start(std::string* err) = 0;
    virtual void stop() = 0;
    virtual std::string describe() const = 0;

    // ---- accounts
    virtual bool getProfile(uint64_t accountId, Profile& out) = 0;            // defaults when none is stored
    virtual bool getProfiles(const std::vector<uint64_t>& ids, std::vector<Profile>& out) = 0;   // same order as ids
    virtual bool editProfile(uint64_t accountId, const std::string& username, const ProfileEdit& e) = 0;
    virtual bool profileIds(ProfileFilter f, std::vector<uint64_t>& out) = 0;
    virtual bool commit(Commit& c) = 0;

    // ---- history and statistics
    virtual bool logins(uint64_t accountId, Page p, std::vector<LoginRow>& out, int64_t& total) = 0;
    // accountId 0 = everybody; kind nullptr = all kinds. Newest first.
    virtual bool rewards(uint64_t accountId, const RewardKind* kind, Page p, std::vector<RewardRow>& out, int64_t& total) = 0;
    // Coins received per kind (index = kind - 1).
    virtual bool rewardSums(uint64_t accountId, int64_t (&coins)[kRewardKinds]) = 0;
    // One row per day from..to, days without activity included.
    virtual bool daily(int64_t fromDay, int64_t toDay, std::vector<DailyStats>& out) = 0;
    virtual bool leaders(int64_t fromDay, int64_t toDay, int limit, std::vector<LeaderRow>& out) = 0;
    virtual bool totals(PortalTotals& out) = 0;

    // ---- settings (JSON documents by name)
    virtual bool getSetting(const std::string& name, std::string& json) = 0;  // "" when unset
    virtual bool putSetting(const std::string& name, const std::string& json) = 0;

    // ---- content. put*: id 0 inserts and sets the id, otherwise replaces the record.
    virtual bool files(const FileKind* kind, std::vector<StoredFile>& out) = 0;          // newest first
    virtual bool file(uint64_t id, StoredFile& out) = 0;
    virtual bool putFile(StoredFile& f) = 0;
    virtual bool removeFile(uint64_t id) = 0;
    virtual bool ads(std::vector<Ad>& out) = 0;                                          // by sortOrder, id
    virtual bool putAd(Ad& a) = 0;
    virtual bool removeAd(uint64_t id) = 0;
    virtual bool news(std::vector<News>& out) = 0;                                       // pinned first, then newest
    virtual bool putNews(News& n) = 0;
    virtual bool removeNews(uint64_t id) = 0;
    virtual bool releases(std::vector<AppRelease>& out) = 0;                             // newest first
    virtual bool putRelease(AppRelease& r) = 0;                                          // keeps the download counter
    virtual bool removeRelease(uint64_t id) = 0;
    virtual bool countDownload(uint64_t releaseId) = 0;

    // ---- feedback (accountId 0 = everybody, status nullptr = any). Newest first.
    virtual bool feedback(uint64_t accountId, const FeedbackStatus* status, Page p, std::vector<Feedback>& out, int64_t& total) = 0;
    virtual bool feedbackById(uint64_t id, Feedback& out) = 0;
    virtual bool putFeedback(Feedback& f) = 0;
};

std::unique_ptr<PortalStore> createPortalStore(const ServerSettings& s, std::string* err);

} // namespace arena::portal
