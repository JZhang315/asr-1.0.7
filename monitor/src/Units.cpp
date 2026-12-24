// Units.cpp - see Units.h.
#include "Units.h"

#include <QStringList>

#include <cmath>

namespace arena::monitor::units {

namespace {

QString fixed(double v, int decimals) {
    if (decimals < 0) decimals = 0;
    QString s = QString::number(v, 'f', decimals);
    if (s == "-0" || s.startsWith("-0.") || s == "-0.0") {
        bool allZero = true;
        for (QChar c : s) if (c.isDigit() && c != '0') { allZero = false; break; }
        if (allZero) s.remove(0, 1);
    }
    return s;
}

QString trimmed(double v, int maxDecimals) {
    QString s = fixed(v, maxDecimals);
    if (s.contains('.')) {
        while (s.endsWith('0')) s.chop(1);
        if (s.endsWith('.')) s.chop(1);
    }
    if (s == "-0") s = "0";
    return s;
}

// Number of decimals that keeps about three significant digits for |v| in [1, 1000).
int sigDecimals(double scaled) {
    double a = std::fabs(scaled);
    if (a >= 100) return 0;
    if (a >= 10) return 1;
    return 2;
}

struct Scaled { double value; QString suffix; };

Scaled scale(double v, double base, const QStringList& suffixes) {
    double a = std::fabs(v);
    int k = 0;
    while (a >= base && k < suffixes.size() - 1) { a /= base; v /= base; ++k; }
    return {v, suffixes.at(k)};
}

} // namespace

bool isNull(double v) { return std::isnan(v) || std::isinf(v); }

QString number(double v, int maxDecimals) {
    if (isNull(v)) return "N/A";
    return trimmed(v, maxDecimals);
}

QString percent(double v, int decimals) {
    if (isNull(v)) return "N/A";
    return fixed(v, decimals) + "%";
}

QString bytesIEC(double v, int decimals) {
    if (isNull(v)) return "N/A";
    static const QStringList s = {"B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    Scaled r = scale(v, 1024.0, s);
    if (r.suffix == "B") return trimmed(r.value, 0) + " B";
    return (decimals < 0 ? trimmed(r.value, 2) : fixed(r.value, decimals)) + " " + r.suffix;
}

QString bitsPerSec(double v, int decimals) {
    if (isNull(v)) return "N/A";
    static const QStringList s = {"b/s", "kb/s", "Mb/s", "Gb/s", "Tb/s", "Pb/s"};
    Scaled r = scale(v, 1000.0, s);
    if (r.suffix == "b/s") return trimmed(r.value, 0) + " b/s";
    return (decimals < 0 ? trimmed(r.value, 2) : fixed(r.value, decimals)) + " " + r.suffix;
}

QString duration(double seconds) {
    if (isNull(seconds)) return "N/A";
    double s = std::fabs(seconds);
    auto unit = [](double value, const char* one, const char* many) {
        QString n = fixed(value, 1);
        return n + " " + (n == "1.0" ? one : many);
    };
    if (s < 60) return trimmed(s, 0) + " s";
    if (s < 3600) return trimmed(s / 60.0, 0) + " min";
    if (s < 86400) return unit(s / 3600.0, "hour", "hours");
    if (s < 7 * 86400) return unit(s / 86400.0, "day", "days");
    if (s < 365 * 86400) return unit(s / (7 * 86400.0), "week", "weeks");
    return unit(s / (365 * 86400.0), "year", "years");
}

QString shortCount(double v) {
    if (isNull(v)) return "N/A";
    double a = std::fabs(v);
    if (a < 1000) return trimmed(v, a < 10 ? 2 : (a < 100 ? 1 : 0));
    static const QStringList s = {"", "K", "Mil", "Bil", "Tri"};
    Scaled r = scale(v, 1000.0, s);
    return fixed(r.value, sigDecimals(r.value)) + " " + r.suffix;
}

bool isBinary(Unit u) { return u == Unit::Bytes; }

QString format(Unit u, double v, int decimals) {
    if (isNull(v)) return "N/A";
    switch (u) {
        case Unit::Percent:    return percent(v, decimals < 0 ? 1 : decimals);
        case Unit::Bytes:      return bytesIEC(v, decimals < 0 ? 2 : decimals);
        case Unit::BitsPerSec: return bitsPerSec(v, decimals < 0 ? 2 : decimals);
        case Unit::Short:      return shortCount(v);
        case Unit::PerSecond:  return shortCount(v) + "/s";
        case Unit::PerMinute:  return shortCount(v) + "/min";
        case Unit::Micros:     return trimmed(v, decimals < 0 ? 1 : decimals) + QString::fromUtf8(" \xC2\xB5s");
        case Unit::Millis:     return trimmed(v, decimals < 0 ? 1 : decimals) + " ms";
        case Unit::Duration:   return duration(v);
        case Unit::Load:       return fixed(v, decimals < 0 ? 2 : decimals);
        case Unit::None:       break;
    }
    return trimmed(v, decimals < 0 ? 2 : decimals);
}

QString formatAxis(Unit u, double v) {
    if (isNull(v)) return QString();
    switch (u) {
        case Unit::Percent:    return trimmed(v, 2) + "%";
        case Unit::Bytes:      return bytesIEC(v, -1);
        case Unit::BitsPerSec: return bitsPerSec(v, -1);
        case Unit::Short:
        case Unit::PerSecond:
        case Unit::PerMinute: {
            double a = std::fabs(v);
            if (a < 1000) return trimmed(v, 2);
            static const QStringList s = {"", "K", "Mil", "Bil", "Tri"};
            Scaled r = scale(v, 1000.0, s);
            return trimmed(r.value, 2) + " " + r.suffix;
        }
        case Unit::Micros:     return trimmed(v, 2) + QString::fromUtf8(" \xC2\xB5s");
        case Unit::Millis:     return trimmed(v, 2) + " ms";
        case Unit::Duration:   return duration(v);
        case Unit::Load:       return trimmed(v, 2);
        case Unit::None:       break;
    }
    return trimmed(v, 2);
}

} // namespace arena::monitor::units
