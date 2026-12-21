// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Windows: the server as a tray icon, with a menu to open the admin page and
// to stop the server. The server itself runs on a thread of its own.
#ifdef _WIN32
#include "platform.h"
#include <thread>
#include <windows.h>
#include <shellapi.h>

namespace {
constexpr UINT WM_TRAY = WM_APP + 1, WM_WORK_ENDED = WM_APP + 2;
constexpr UINT ID_OPEN = 1, ID_QUIT = 2;
std::string url;
NOTIFYICONDATAW icon{};
UINT taskbarCreated = 0;

void addIcon(HWND w) {
    icon.cbSize = sizeof icon;
    icon.hWnd = w;
    icon.uID = 1;
    icon.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    icon.uCallbackMessage = WM_TRAY;
    icon.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    if (!icon.hIcon) icon.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));    // IDI_APPLICATION
    lstrcpynW(icon.szTip, L"RetroBeeb Server", ARRAYSIZE(icon.szTip));
    Shell_NotifyIconW(NIM_ADD, &icon);
}

void showMenu(HWND w) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_OPEN, L"Open the admin page");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_QUIT, L"Stop RetroBeeb Server");
    SetMenuDefaultItem(m, ID_OPEN, FALSE);
    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(w);                     // (so the menu closes when clicked away from)
    TrackPopupMenu(m, TPM_RIGHTBUTTON, p.x, p.y, 0, w, nullptr);
    PostMessageW(w, WM_NULL, 0, 0);
    DestroyMenu(m);
}

LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_TRAY) {
        if (LOWORD(lp) == WM_LBUTTONDBLCLK || LOWORD(lp) == WM_LBUTTONUP) plat::openUrl(url);
        else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) showMenu(w);
        return 0;
    }
    if (msg == WM_COMMAND) {
        if (LOWORD(wp) == ID_OPEN) plat::openUrl(url);
        else if (LOWORD(wp) == ID_QUIT) DestroyWindow(w);
        return 0;
    }
    if (msg == WM_WORK_ENDED) { DestroyWindow(w); return 0; }
    if (msg == WM_DESTROY) { Shell_NotifyIconW(NIM_DELETE, &icon); PostQuitMessage(0); return 0; }
    if (taskbarCreated && msg == taskbarCreated) { addIcon(w); return 0; }    // Explorer restarted
    return DefWindowProcW(w, msg, wp, lp);
}
}  // namespace

namespace plat {
int trayApp(const std::string& adminUrl, int (*work)(), void (*stop)()) {
    url = adminUrl;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW c{};
    c.lpfnWndProc = proc;
    c.hInstance = inst;
    c.lpszClassName = L"RetroBeebServerTray";
    RegisterClassW(&c);
    HWND w = CreateWindowW(c.lpszClassName, L"RetroBeeb Server", 0, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    addIcon(w);

    int rc = 0;
    std::thread t([&] { rc = work(); PostMessageW(w, WM_WORK_ENDED, 0, 0); });
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    stop();
    t.join();
    return rc;
}
}  // namespace plat
#endif
