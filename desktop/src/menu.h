// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The app's menus, described once: drawn by Dear ImGui as a menu bar in the
// window, or (macOS) as the native menu bar at the top of the screen.
#pragma once
#include "platform.h"
#include <functional>
#include <string>
#include <vector>

struct MenuNode {
    std::string label;
    char key = 0;               // shortcut letter (Cmd on a Mac, Ctrl+Shift elsewhere)
    bool ctrl = false;          // also needs Ctrl (Mac: Ctrl+Cmd)
    bool separator = false;
    bool enabled = true;
    bool checked = false;
    std::string tooltip;
    std::function<void()> action;
    std::vector<MenuNode> children;   // a submenu when not empty

    static MenuNode sep() { MenuNode n; n.separator = true; return n; }
    static MenuNode item(std::string l, std::function<void()> a, char k = 0, bool on = false, bool en = true) {
        MenuNode n; n.label = std::move(l); n.action = std::move(a); n.key = k; n.checked = on; n.enabled = en; return n;
    }
    static MenuNode sub(std::string l, std::vector<MenuNode> c, bool en = true) {
        MenuNode n; n.label = std::move(l); n.children = std::move(c); n.enabled = en; return n;
    }
};

#ifdef KB_MACOS
// Puts the menus in the Mac's menu bar. `provider` is asked again whenever a
// menu opens (and for shortcuts), so ticks and lists stay current. The
// application menu (About, licences, Hide, Quit) and the Window menu are added.
void macInstallMenus(std::function<std::vector<MenuNode>()> provider,
                     std::function<void()> about, std::function<void()> licences, std::function<void()> quit);
// Off: the File/Edit/Computer/View shortcuts let Cmd combinations through to
// the emulated computer (Quit and Hide still work).
void macMenuShortcuts(bool on);
#else
inline void macMenuShortcuts(bool) {}
#endif
