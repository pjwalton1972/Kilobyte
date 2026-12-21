// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The few things the server does differently on Linux, macOS and Windows:
// files and folders, where its data and bundled files live, and opening
// the admin page in a browser.
#pragma once
#include <ctime>
#include <string>
#include <vector>

namespace plat {
// The local time, safely from any thread.
inline void localTime(time_t t, tm& out) {
#ifdef _WIN32
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
}
bool exists(const std::string& p);
// Makes a folder (and any missing above it); true if it's there afterwards.
bool makeDir(const std::string& p);
// Moves from over to, replacing to if it's there (rename() won't on Windows).
bool replace(const std::string& from, const std::string& to);
// The names of the files in a folder.
std::vector<std::string> list(const std::string& dir);

// Where settings, discs and files are kept, and where the files that come
// with the server are: /var/lib/retrobeeb-server and
// /usr/share/retrobeeb-server/bundled on Linux; in the user's Application
// Support (macOS) or AppData (Windows), and beside the program, elsewhere.
std::string defaultDataDir();
std::string defaultBundleDir();

// The program's own folder (on macOS, the app's Resources folder when it's
// inside an app).
std::string programDir();

void openUrl(const std::string& url);
// A message the user must see: a dialog on macOS and Windows, stderr elsewhere.
void alert(const std::string& message);

// macOS and Windows: the server is an app with a menu bar / tray icon (open
// the admin page, quit). It runs work() on a thread of its own, and returns
// when the user quits, after asking stop() and waiting for work() to end.
// Elsewhere (and with --console) the server runs work() itself.
#if defined(__APPLE__) || defined(_WIN32)
#define RB_TRAY_APP 1
int trayApp(const std::string& adminUrl, int (*work)(), void (*stop)());
#endif
}  // namespace plat
