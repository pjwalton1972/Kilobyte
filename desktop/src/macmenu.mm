// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The native macOS menu bar, built from the app's MenuNode description.
#import <Cocoa/Cocoa.h>
#include "menu.h"
#include "product.h"
#include <memory>

namespace {
std::function<std::vector<MenuNode>()> gProvider;
std::function<void()> gAbout, gLicences, gQuit;
bool gShortcuts = true;
}

@interface KBMenuTarget : NSObject <NSMenuDelegate> {
@public
    std::vector<std::function<void()>> actions;   // tag -> action, for the current build
}
- (void)run:(NSMenuItem*)item;
@end

static void fill(NSMenu* menu, const std::vector<MenuNode>& nodes, KBMenuTarget* t);

static NSString* str(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()]; }

static void fill(NSMenu* menu, const std::vector<MenuNode>& nodes, KBMenuTarget* t) {
    for (const MenuNode& n : nodes) {
        if (n.separator) { [menu addItem:[NSMenuItem separatorItem]]; continue; }
        NSString* key = (n.key && gShortcuts) ? [NSString stringWithFormat:@"%c", n.key] : @"";
        NSMenuItem* it = [[NSMenuItem alloc] initWithTitle:str(n.label) action:nil keyEquivalent:key];
        if (n.key && gShortcuts) it.keyEquivalentModifierMask = NSEventModifierFlagCommand | (n.ctrl ? NSEventModifierFlagControl : 0);
        it.state = n.checked ? NSControlStateValueOn : NSControlStateValueOff;
        if (!n.tooltip.empty()) it.toolTip = str(n.tooltip);
        if (!n.children.empty()) {
            NSMenu* sub = [[NSMenu alloc] initWithTitle:str(n.label)];
            sub.autoenablesItems = NO;
            fill(sub, n.children, t);
            it.submenu = sub;
        } else if (n.action) {
            it.target = t;
            it.action = @selector(run:);
            it.tag = NSInteger(t->actions.size());
            t->actions.push_back(n.action);
        }
        it.enabled = n.enabled;
        [menu addItem:it];
    }
}

@implementation KBMenuTarget
- (void)run:(NSMenuItem*)item {
    size_t i = size_t(item.tag);
    if (i < actions.size()) { auto a = actions[i]; a(); }
}
// Rebuild a top-level menu from the current state whenever it's about to
// open or a shortcut is being looked up.
- (void)menuNeedsUpdate:(NSMenu*)menu {
    if (!gProvider) return;
    NSInteger index = [[NSApp mainMenu] indexOfItemWithSubmenu:menu] - 1;   // after the application menu
    std::vector<MenuNode> top = gProvider();
    if (index < 0 || size_t(index) >= top.size()) return;
    [menu removeAllItems];
    actions.clear();
    fill(menu, top[size_t(index)].children, self);
}
// The standard Mac About panel: name, icon and version come from Info.plist.
- (void)about:(id)sender {
#ifdef KB_RETROBEEB
    NSString* credits = @"An emulator of the BBC Micro and Acorn's BBC computers.\n\n"
#else
    NSString* credits = @"An emulator of classic home computers.\n\n"
#endif
        "\u00A9 2026 Pete Walton. Made using AI from Claude.\n"
        "Free software under the GNU GPL v3 or later.\n"
        APP_SITE;
    NSDictionary* attrs = @{NSFontAttributeName: [NSFont systemFontOfSize:[NSFont smallSystemFontSize]],
                            NSForegroundColorAttributeName: [NSColor labelColor]};
    NSMutableParagraphStyle* para = [NSMutableParagraphStyle new];
    para.alignment = NSTextAlignmentCenter;
    NSMutableDictionary* a = [attrs mutableCopy];
    a[NSParagraphStyleAttributeName] = para;
    [NSApp orderFrontStandardAboutPanelWithOptions:@{
        NSAboutPanelOptionCredits: [[NSAttributedString alloc] initWithString:credits attributes:a]}];
    (void)gAbout;
}
- (void)licences:(id)sender { if (gLicences) gLicences(); }
- (void)quit:(id)sender { if (gQuit) gQuit(); }
@end

// Rebuild the menus (after the app menu) with or without their shortcuts.
void macMenuShortcuts(bool on) {
    if (gShortcuts == on) return;
    gShortcuts = on;
    NSMenu* bar = [NSApp mainMenu];
    for (NSInteger i = 1; i < bar.numberOfItems; i++) {
        NSMenu* m = [bar itemAtIndex:i].submenu;
        if ([m.delegate respondsToSelector:@selector(menuNeedsUpdate:)]) [(id<NSMenuDelegate>)m.delegate menuNeedsUpdate:m];
    }
}

void macInstallMenus(std::function<std::vector<MenuNode>()> provider,
                     std::function<void()> about, std::function<void()> licences, std::function<void()> quit) {
    gProvider = std::move(provider);
    gAbout = std::move(about);
    gLicences = std::move(licences);
    gQuit = std::move(quit);
    // One target per top-level menu, each keeping its own actions.
    static NSMutableArray* targets = [NSMutableArray array];

    NSMenu* bar = [[NSMenu alloc] init];

    NSMenuItem* appItem = [[NSMenuItem alloc] init];
    NSMenu* app = [[NSMenu alloc] initWithTitle:@APP_NAME];
    KBMenuTarget* appTarget = [KBMenuTarget new];
    [targets addObject:appTarget];
    NSMenuItem* it = [app addItemWithTitle:@"About " APP_NAME action:@selector(about:) keyEquivalent:@""];
    it.target = appTarget;
    it = [app addItemWithTitle:@"Open-Source Licences" action:@selector(licences:) keyEquivalent:@""];
    it.target = appTarget;
    [app addItem:[NSMenuItem separatorItem]];
    [app addItemWithTitle:@"Hide " APP_NAME action:@selector(hide:) keyEquivalent:@"h"];
    it = [app addItemWithTitle:@"Hide Others" action:@selector(hideOtherApplications:) keyEquivalent:@"h"];
    it.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagOption;
    [app addItemWithTitle:@"Show All" action:@selector(unhideAllApplications:) keyEquivalent:@""];
    [app addItem:[NSMenuItem separatorItem]];
    it = [app addItemWithTitle:@"Quit " APP_NAME action:@selector(quit:) keyEquivalent:@"q"];
    it.target = appTarget;
    appItem.submenu = app;
    [bar addItem:appItem];

    for (const MenuNode& top : gProvider()) {
        NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:str(top.label) action:nil keyEquivalent:@""];
        NSMenu* menu = [[NSMenu alloc] initWithTitle:str(top.label)];
        menu.autoenablesItems = NO;
        KBMenuTarget* t = [KBMenuTarget new];
        [targets addObject:t];
        menu.delegate = t;
        fill(menu, top.children, t);
        item.submenu = menu;
        [bar addItem:item];
    }

    NSMenuItem* winItem = [[NSMenuItem alloc] init];
    NSMenu* win = [[NSMenu alloc] initWithTitle:@"Window"];
    [win addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [win addItemWithTitle:@"Zoom" action:@selector(performZoom:) keyEquivalent:@""];
    winItem.submenu = win;
    [bar addItem:winItem];

    [NSApp setMainMenu:bar];
    [NSApp setWindowsMenu:win];
}
