// PortalTypes.h - records of the player portal: account profiles, login and
// battle history, the reward ledger, advertisements, news, files, application
// releases and user feedback.
#pragma once

#include "core/Json.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace arena::portal {

enum class Role : uint8_t { User = 0, Admin = 1 };
enum class AccountStatus : uint8_t { Active = 0, Banned = 1 };

// Everything the portal knows about an account besides the credentials and battle totals kept
// in db::AccountRecord. An account without a stored profile has the defaults below.
struct Profile {
    uint64_t accountId = 0;
    std::string username;
    Role role = Role::User;
    AccountStatus status = AccountStatus::Active;
    std::string banReason;
    std::string nickname, email;
    std::string birthday;                // "YYYY-MM-DD" or empty
    int64_t coins = 0;                   // always equals the sum of the account's ledger
    uint32_t logins = 0;
    int64_t lastLoginMs = 0;
    int64_t lastLoginDay = -1;           // last day that counted for the streak
    uint32_t streak = 0, bestStreak = 0; // consecutive days
};

// Fields an edit changes; unset ones stay as they are.
struct ProfileEdit {
    std::optional<std::string> nickname, email, birthday, banReason;
    std::optional<Role> role;
    std::optional<AccountStatus> status;
};

enum class LoginSource : uint8_t { Game = 0, Web = 1 };

struct LoginRow {
    uint64_t accountId = 0;
    int64_t atMs = 0;
    int64_t day = 0;
    LoginSource source = LoginSource::Game;
    std::string ip;
};

struct BattleRow {
    uint64_t accountId = 0;
    uint32_t roomId = 0;
    int64_t startedMs = 0;               // with roomId: identifies the battle
    int64_t atMs = 0;
    int64_t day = 0;
    bool won = false;
    uint16_t kills = 0, deaths = 0;
};

enum class RewardKind : uint8_t { RandomLogin = 1, Birthday = 2, Winner = 3, Streak = 4 };
constexpr int kRewardKinds = 4;
const char* toString(RewardKind k);                          // "random_login", "birthday", "winner", "streak"
bool parseRewardKind(const std::string& s, RewardKind& out);

// One reward. (accountId, kind, ref) is unique: ref names the occasion (the day, the birthday
// year, the battle), which is what makes granting a reward safe to repeat.
struct RewardRow {
    uint64_t id = 0;
    uint64_t accountId = 0;
    std::string username;                // filled by queries
    RewardKind kind = RewardKind::RandomLogin;
    std::string ref;
    int64_t amount = 0;
    int64_t balance = 0;                 // coins after this reward
    int64_t atMs = 0;
    int64_t day = 0;
    bool granted = false;                // set by PortalStore::commit(); false = this occasion was paid before
};

// Amounts and switches an administrator controls.
struct RewardSettings {
    bool randomLoginEnabled = true;
    int64_t randomLoginMin = 10, randomLoginMax = 100;
    bool birthdayEnabled = true;
    int64_t birthdayAmount = 500;
    bool winnerEnabled = true;
    int64_t winnerAmount = 50;
    bool winnerBotsCount = true;         // also reward wins against teams of bots only
    bool streakEnabled = true;
    int64_t streakAmount = 1000;
    int streakDays = 30;

    Json toJson() const;
    // Missing members keep their current value. False with a message on an invalid value.
    bool fromJson(const Json& j, std::string* err);
};

enum class FileKind : uint8_t { Image = 0, File = 1, App = 2 };
const char* toString(FileKind k);
bool parseFileKind(const std::string& s, FileKind& out);

struct StoredFile {
    uint64_t id = 0;
    FileKind kind = FileKind::File;
    std::string name;                    // original file name (display and download name)
    std::string diskName;                // name inside <data_dir>/portal/files
    std::string contentType;
    uint64_t size = 0;
    std::string sha256;
    bool shared = false;                 // kind File: listed on the players' download page
    std::string uploadedBy;
    int64_t createdMs = 0;
};

enum class AdType : uint8_t { Image = 0, Text = 1 };

struct Ad {
    uint64_t id = 0;
    AdType type = AdType::Image;
    std::string title;
    std::string text;
    uint64_t imageId = 0;                // type Image
    int64_t sortOrder = 0;               // lower first
    bool active = true;
    int64_t startMs = 0, endMs = 0;      // 0 = no limit
    int64_t createdMs = 0, updatedMs = 0;
};

struct News {
    uint64_t id = 0;
    std::string title;
    std::string body;                    // plain text, blank lines separate paragraphs
    uint64_t imageId = 0;                // optional
    bool pinned = false;
    bool published = true;
    int64_t publishMs = 0;               // hidden from players before this time
    int64_t createdMs = 0, updatedMs = 0;
};

struct AppRelease {
    uint64_t id = 0;
    std::string platform;                // windows, android, linux, macos, ios
    std::string version;                 // "1.2.3"
    std::string notes;
    uint64_t fileId = 0;
    bool mandatory = false;
    bool published = true;
    uint64_t downloads = 0;
    int64_t createdMs = 0;
};

enum class FeedbackStatus : uint8_t { Open = 0, InProgress = 1, Closed = 2 };
const char* toString(FeedbackStatus s);
bool parseFeedbackStatus(const std::string& s, FeedbackStatus& out);

struct Feedback {
    uint64_t id = 0;
    uint64_t accountId = 0;
    std::string username;
    std::string category;                // bug, suggestion, account, other
    std::string title;
    std::string message;
    FeedbackStatus status = FeedbackStatus::Open;
    std::string reply;
    std::string repliedBy;
    int64_t repliedMs = 0;
    int64_t createdMs = 0;
};

// ---------------------------------------------------------------- statistics

struct DailyStats {
    int64_t day = 0;
    int64_t logins = 0, players = 0;     // players = distinct accounts
    int64_t battles = 0, wins = 0;       // counted per player
    int64_t rewardCoins[kRewardKinds] = {};   // index = kind - 1
    int64_t rewardCount[kRewardKinds] = {};
};

struct LeaderRow {
    uint64_t accountId = 0;
    std::string username, nickname;
    int64_t battles = 0, wins = 0, kills = 0;
};

struct PortalTotals {
    int64_t banned = 0, admins = 0;
    int64_t coins = 0;                   // held by all players together
    int64_t openFeedback = 0;
};

} // namespace arena::portal
