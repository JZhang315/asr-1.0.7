// FilePortalStore.h - portal storage without a database. Everything is held in
// memory; on disk under <data_dir>/portal:
//   state.json      settings, edited profile fields, content, feedback (rewritten on every change)
//   journal.jsonl   one line per commit: logins, battles and rewards (append only)
// Coins, streaks and counters are not stored separately: they are rebuilt from
// the journal at start, so they can never disagree with the history.
#pragma once

#include "portal/PortalStore.h"

#include <fstream>
#include <map>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace arena::portal {

class FilePortalStore final : public PortalStore {
public:
    explicit FilePortalStore(std::string dataDir);

    bool start(std::string* err) override;
    void stop() override;
    std::string describe() const override { return "file:" + dir_; }

    bool getProfile(uint64_t accountId, Profile& out) override;
    bool getProfiles(const std::vector<uint64_t>& ids, std::vector<Profile>& out) override;
    bool editProfile(uint64_t accountId, const std::string& username, const ProfileEdit& e) override;
    bool profileIds(ProfileFilter f, std::vector<uint64_t>& out) override;
    bool commit(Commit& c) override;

    bool logins(uint64_t accountId, Page p, std::vector<LoginRow>& out, int64_t& total) override;
    bool rewards(uint64_t accountId, const RewardKind* kind, Page p, std::vector<RewardRow>& out, int64_t& total) override;
    bool rewardSums(uint64_t accountId, int64_t (&coins)[kRewardKinds]) override;
    bool daily(int64_t fromDay, int64_t toDay, std::vector<DailyStats>& out) override;
    bool leaders(int64_t fromDay, int64_t toDay, int limit, std::vector<LeaderRow>& out) override;
    bool totals(PortalTotals& out) override;

    bool getSetting(const std::string& name, std::string& json) override;
    bool putSetting(const std::string& name, const std::string& json) override;

    bool files(const FileKind* kind, std::vector<StoredFile>& out) override;
    bool file(uint64_t id, StoredFile& out) override;
    bool putFile(StoredFile& f) override;
    bool removeFile(uint64_t id) override;
    bool ads(std::vector<Ad>& out) override;
    bool putAd(Ad& a) override;
    bool removeAd(uint64_t id) override;
    bool news(std::vector<News>& out) override;
    bool putNews(News& n) override;
    bool removeNews(uint64_t id) override;
    bool releases(std::vector<AppRelease>& out) override;
    bool putRelease(AppRelease& r) override;
    bool removeRelease(uint64_t id) override;
    bool countDownload(uint64_t releaseId) override;

    bool feedback(uint64_t accountId, const FeedbackStatus* status, Page p, std::vector<Feedback>& out, int64_t& total) override;
    bool feedbackById(uint64_t id, Feedback& out) override;
    bool putFeedback(Feedback& f) override;

private:
    // All of these expect mu_ to be held.
    Profile& profile(uint64_t accountId);
    void apply(const Commit& c);
    bool loadState(std::string* err);
    bool loadJournal(std::string* err);
    bool saveState();

    std::string dir_;
    std::mutex mu_;
    std::ofstream journal_;
    uint64_t nextId_ = 1;                        // content records share one id sequence
    uint64_t nextRewardId_ = 1;

    std::unordered_map<uint64_t, Profile> profiles_;
    std::vector<LoginRow> logins_;
    std::vector<BattleRow> battles_;
    std::vector<RewardRow> rewards_;
    std::unordered_set<std::string> battleKeys_, rewardKeys_;

    std::map<std::string, std::string> settings_;
    std::map<uint64_t, StoredFile> files_;
    std::map<uint64_t, Ad> ads_;
    std::map<uint64_t, News> news_;
    std::map<uint64_t, AppRelease> releases_;
    std::map<uint64_t, Feedback> feedback_;
};

} // namespace arena::portal
