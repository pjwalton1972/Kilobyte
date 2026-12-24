// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The host's local time for the emulated clocks, on POSIX systems and Windows
// (which has localtime_s for localtime_r). Windows builds
// include this in every file (see desktop/CMakeLists.txt).
#pragma once
#include <ctime>

#ifdef _WIN32
inline struct tm* localtime_r(const time_t* t, struct tm* r) { return localtime_s(r, t) == 0 ? r : nullptr; }
inline struct tm* gmtime_r(const time_t* t, struct tm* r) { return gmtime_s(r, t) == 0 ? r : nullptr; }
#endif

// The time in seconds of a date and time in UTC (timegm, which not every system has).
inline long long utcSeconds(const struct tm& t) {
    long long y = t.tm_year + 1900LL, m = t.tm_mon + 1;
    if (m <= 2) { y--; m += 12; }
    long long era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    long long doy = (153 * (m - 3) + 2) / 5 + t.tm_mday - 1;
    long long days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return days * 86400 + t.tm_hour * 3600LL + t.tm_min * 60LL + t.tm_sec;
}

// The host's offset from UTC at time t, in seconds (summer time included).
inline long hostUtcOffset(time_t t) {
    struct tm lt;
    localtime_r(&t, &lt);
    return long(utcSeconds(lt) - (long long)(t));
}
