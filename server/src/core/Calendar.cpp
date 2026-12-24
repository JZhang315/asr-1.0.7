#include "core/Calendar.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace arena {

// Howard Hinnant's days_from_civil / civil_from_days (proleptic Gregorian).
int64_t daysFromCivil(const CivilDate& d) {
    int64_t y = d.year;
    const int m = d.month;
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t yoe = y - era * 400;
    const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d.day - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

CivilDate civilFromDays(int64_t z) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    CivilDate d;
    d.day = (int)(doy - (153 * mp + 2) / 5 + 1);
    d.month = (int)(mp < 10 ? mp + 3 : mp - 9);
    d.year = (int)(yoe + era * 400 + (d.month <= 2));
    return d;
}

bool isLeapYear(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

bool parseDate(const std::string& s, CivilDate& out) {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
    for (size_t i = 0; i < s.size(); ++i) if (i != 4 && i != 7 && (s[i] < '0' || s[i] > '9')) return false;
    CivilDate d;
    d.year = std::atoi(s.substr(0, 4).c_str());
    d.month = std::atoi(s.substr(5, 2).c_str());
    d.day = std::atoi(s.substr(8, 2).c_str());
    static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (d.year < 1 || d.month < 1 || d.month > 12 || d.day < 1) return false;
    int max = kDays[d.month - 1] + (d.month == 2 && isLeapYear(d.year) ? 1 : 0);
    if (d.day > max) return false;
    out = d;
    return true;
}

std::string formatDate(const CivilDate& d) {
    char b[48];
    std::snprintf(b, sizeof(b), "%04d-%02d-%02d", d.year, d.month, d.day);
    return b;
}

bool isBirthday(const CivilDate& birth, const CivilDate& today) {
    if (birth.month == today.month && birth.day == today.day) return true;
    return birth.month == 2 && birth.day == 29 && today.month == 2 && today.day == 28 && !isLeapYear(today.year);
}

bool DayClock::parse(const std::string& s, DayClock& out) {
    if (s.empty() || s == "local") { out = DayClock(); return true; }
    char* end = nullptr;
    long v = std::strtol(s.c_str(), &end, 10);
    if (!end || *end != '\0' || v < -14 * 60 || v > 14 * 60) return false;
    out = DayClock((int)v);
    return true;
}

int64_t DayClock::dayOf(int64_t wallMs) const {
    if (!local_) {
        int64_t sec = wallMs / 1000 + (int64_t)offsetMin_ * 60;
        return (sec >= 0 ? sec : sec - 86399) / 86400;
    }
    std::time_t t = (std::time_t)(wallMs / 1000);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    CivilDate d;
    d.year = tm.tm_year + 1900; d.month = tm.tm_mon + 1; d.day = tm.tm_mday;
    return daysFromCivil(d);
}

std::string DayClock::describe() const { return local_ ? "server local time" : "UTC" + std::string(offsetMin_ < 0 ? "" : "+") + std::to_string(offsetMin_) + " min"; }

} // namespace arena
