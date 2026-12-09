// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The host's local time for the emulated clocks, on POSIX systems and Windows
// (which has localtime_s for localtime_r and no tm_gmtoff). Windows builds
// include this in every file (see desktop/CMakeLists.txt).
#pragma once
#include <ctime>

#ifdef _WIN32
inline struct tm* localtime_r(const time_t* t, struct tm* r) { return localtime_s(r, t) == 0 ? r : nullptr; }
#endif

// The host's offset from UTC at time t, in seconds (summer time included).
inline long hostUtcOffset(time_t t) {
    struct tm lt;
    localtime_r(&t, &lt);
#ifdef _WIN32
    return long(_mkgmtime(&lt) - t);
#else
    return long(lt.tm_gmtoff);
#endif
}
