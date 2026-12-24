// Calendar.h - civil dates for the daily login rewards. A "day" is the number
// of days since 1970-01-01 in the configured time zone, so consecutive logins
// are simply day N and day N+1.
#pragma once

#include <cstdint>
#include <string>

namespace arena {

struct CivilDate { int year = 1970, month = 1, day = 1; };

int64_t daysFromCivil(const CivilDate& d);
CivilDate civilFromDays(int64_t days);
bool isLeapYear(int year);

// "YYYY-MM-DD"; false when it is not an existing date.
bool parseDate(const std::string& s, CivilDate& out);
std::string formatDate(const CivilDate& d);
inline std::string formatDay(int64_t day) { return formatDate(civilFromDays(day)); }

// Somebody born on 29 February celebrates on 28 February in other years.
bool isBirthday(const CivilDate& birth, const CivilDate& today);

// Maps a wall clock time to its day number: the server's own time zone
// (daylight saving included), or a fixed UTC offset.
class DayClock {
public:
    DayClock() = default;                                              // server local time
    explicit DayClock(int utcOffsetMin) : local_(false), offsetMin_(utcOffsetMin) {}
    // "" or "local" = server local time, otherwise minutes east of UTC (e.g. 540, -300).
    static bool parse(const std::string& s, DayClock& out);
    int64_t dayOf(int64_t wallMs) const;
    std::string describe() const;

private:
    bool local_ = true;
    int offsetMin_ = 0;
};

} // namespace arena
