// Units.h - value formatters shared by gauges, stat tiles, axes and tooltips
// (percent, IEC bytes, bits/s, durations, short counts), as listed at the
// end of docs/monitoring-api.md.
#pragma once

#include <QString>

namespace arena::monitor::units {

enum class Unit {
    None,        // plain number
    Percent,     // 12.3%
    Bytes,       // 1.5 GiB
    BitsPerSec,  // 1.2 Mb/s
    Short,       // 12.5 K
    PerSecond,   // 12.5 K/s
    PerMinute,   // 85.6/min
    Micros,      // 9.0 µs
    Millis,      // 136 ms
    Duration,    // 7.0 weeks
    Load         // 1.18
};

bool isNull(double v);                              // NaN or infinite

QString percent(double v, int decimals = 1);
QString bytesIEC(double v, int decimals = 1);
QString bitsPerSec(double v, int decimals = 1);
QString duration(double seconds);
QString shortCount(double v);
QString number(double v, int maxDecimals = 2);      // trailing zeros removed

// Formatting for values (tooltips, stat tiles). decimals < 0 = unit default.
QString format(Unit u, double v, int decimals = -1);
// Compact formatting for axis tick labels (no superfluous decimals).
QString formatAxis(Unit u, double v);
// True when ticks should be chosen on a 1024 base (bytes).
bool isBinary(Unit u);

} // namespace arena::monitor::units
