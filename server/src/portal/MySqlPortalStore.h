// MySqlPortalStore.h - portal storage in MySQL (portal_* tables, created when
// mysql_auto_schema is on; the same DDL is in tools/schema.sql). Keeps a small
// set of connections; each call borrows one. Compiled to a stub whose start()
// fails when the server is built without a MySQL client library.
#pragma once

#include "db/MySqlAccountRepository.h"
#include "portal/PortalStore.h"

#include <memory>

namespace arena::portal {

class MySqlPortalStore final : public PortalStore {
public:
    explicit MySqlPortalStore(db::MySqlConfig cfg);
    ~MySqlPortalStore() override;

    bool start(std::string* err) override;
    void stop() override;
    std::string describe() const override;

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

    static const char* const* schemaStatements();

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace arena::portal
