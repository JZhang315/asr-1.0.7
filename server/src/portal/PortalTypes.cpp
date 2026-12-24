#include "portal/PortalTypes.h"

namespace arena::portal {

const char* toString(RewardKind k) {
    switch (k) {
        case RewardKind::RandomLogin: return "random_login";
        case RewardKind::Birthday:    return "birthday";
        case RewardKind::Winner:      return "winner";
        case RewardKind::Streak:      return "streak";
    }
    return "?";
}
bool parseRewardKind(const std::string& s, RewardKind& out) {
    for (int i = 1; i <= kRewardKinds; ++i) if (s == toString((RewardKind)i)) { out = (RewardKind)i; return true; }
    return false;
}

const char* toString(FileKind k) {
    switch (k) {
        case FileKind::Image: return "image";
        case FileKind::File:  return "file";
        case FileKind::App:   return "app";
    }
    return "?";
}
bool parseFileKind(const std::string& s, FileKind& out) {
    for (int i = 0; i <= 2; ++i) if (s == toString((FileKind)i)) { out = (FileKind)i; return true; }
    return false;
}

const char* toString(FeedbackStatus s) {
    switch (s) {
        case FeedbackStatus::Open:       return "open";
        case FeedbackStatus::InProgress: return "in_progress";
        case FeedbackStatus::Closed:     return "closed";
    }
    return "?";
}
bool parseFeedbackStatus(const std::string& s, FeedbackStatus& out) {
    for (int i = 0; i <= 2; ++i) if (s == toString((FeedbackStatus)i)) { out = (FeedbackStatus)i; return true; }
    return false;
}

Json RewardSettings::toJson() const {
    return Json::object()
        .set("randomLoginEnabled", randomLoginEnabled).set("randomLoginMin", randomLoginMin).set("randomLoginMax", randomLoginMax)
        .set("birthdayEnabled", birthdayEnabled).set("birthdayAmount", birthdayAmount)
        .set("winnerEnabled", winnerEnabled).set("winnerAmount", winnerAmount).set("winnerBotsCount", winnerBotsCount)
        .set("streakEnabled", streakEnabled).set("streakAmount", streakAmount).set("streakDays", streakDays);
}

bool RewardSettings::fromJson(const Json& j, std::string* err) {
    RewardSettings n = *this;
    std::string why;
    auto flag = [&](const char* key, bool& v) {
        const Json* x = j.find(key);
        if (!x) return;
        if (!x->isBool()) { why = std::string(key) + " must be true or false"; return; }
        v = x->asBool();
    };
    auto number = [&](const char* key, int64_t& v, int64_t lo, int64_t hi) {
        const Json* x = j.find(key);
        if (!x) return;
        if (!x->isInteger() || x->asInt() < lo || x->asInt() > hi) {
            why = std::string(key) + " must be a whole number from " + std::to_string(lo) + " to " + std::to_string(hi);
            return;
        }
        v = x->asInt();
    };
    constexpr int64_t kMax = 1000000000;   // coins per reward
    int64_t days = n.streakDays;
    flag("randomLoginEnabled", n.randomLoginEnabled);
    number("randomLoginMin", n.randomLoginMin, 1, kMax);
    number("randomLoginMax", n.randomLoginMax, 1, kMax);
    flag("birthdayEnabled", n.birthdayEnabled);
    number("birthdayAmount", n.birthdayAmount, 1, kMax);
    flag("winnerEnabled", n.winnerEnabled);
    number("winnerAmount", n.winnerAmount, 1, kMax);
    flag("winnerBotsCount", n.winnerBotsCount);
    flag("streakEnabled", n.streakEnabled);
    number("streakAmount", n.streakAmount, 1, kMax);
    number("streakDays", days, 2, 365);
    n.streakDays = (int)days;
    if (why.empty() && n.randomLoginMin > n.randomLoginMax) why = "randomLoginMin must not be larger than randomLoginMax";
    if (!why.empty()) { if (err) *err = why; return false; }
    *this = n;
    return true;
}

} // namespace arena::portal
