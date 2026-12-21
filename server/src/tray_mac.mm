// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// macOS: the server as a menu bar item, with a menu to open the admin page
// and to quit. The server itself runs on a thread of its own.
#include "platform.h"
#import <Cocoa/Cocoa.h>
#include <atomic>
#include <thread>

static std::string adminUrl;
static int (*workFn)() = nullptr;
static void (*stopFn)() = nullptr;
static std::thread worker;
static std::atomic<int> workResult{0};

@interface RBServerDelegate : NSObject <NSApplicationDelegate>
@property(strong) NSStatusItem* item;
@end

@implementation RBServerDelegate
- (void)applicationDidFinishLaunching:(NSNotification*)n {
    (void)n;
    self.item = [[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength];
    NSImage* img = nil;
    if (@available(macOS 11.0, *)) img = [NSImage imageWithSystemSymbolName:@"server.rack" accessibilityDescription:@"RetroBeeb Server"];
    if (img) { [img setTemplate:YES]; self.item.button.image = img; }
    else self.item.button.title = @"RB";
    self.item.button.toolTip = @"RetroBeeb Server";
    NSMenu* m = [[NSMenu alloc] init];
    [m addItemWithTitle:@"Open the Admin Page" action:@selector(openPanel:) keyEquivalent:@""].target = self;
    [m addItem:[NSMenuItem separatorItem]];
    [m addItemWithTitle:@"Quit RetroBeeb Server" action:@selector(terminate:) keyEquivalent:@"q"];
    self.item.menu = m;

    worker = std::thread([] {
        workResult = workFn();
        // the server stopped by itself: the app goes too
        dispatch_async(dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; });
    });
}
- (void)openPanel:(id)sender { (void)sender; plat::openUrl(adminUrl); }
// Opening the app again (from the Dock, Launchpad or Finder) shows the admin page.
- (BOOL)applicationShouldHandleReopen:(NSApplication*)a hasVisibleWindows:(BOOL)v {
    (void)a; (void)v;
    plat::openUrl(adminUrl);
    return NO;
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)a {
    (void)a;
    stopFn();
    if (worker.joinable()) worker.join();
    return NSTerminateNow;
}
@end

namespace plat {
void openUrl(const std::string& url) {
    NSString* s = [NSString stringWithUTF8String:url.c_str()];
    [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:s]];
}

void alert(const std::string& message) {
    fprintf(stderr, "%s\n", message.c_str());
    @autoreleasepool {
        [NSApplication sharedApplication];
        NSAlert* a = [[NSAlert alloc] init];
        a.messageText = @"RetroBeeb Server";
        a.informativeText = [NSString stringWithUTF8String:message.c_str()];
        [NSApp activateIgnoringOtherApps:YES];
        [a runModal];
    }
}

int trayApp(const std::string& url, int (*work)(), void (*stop)()) {
    adminUrl = url; workFn = work; stopFn = stop;
    @autoreleasepool {
        NSApplication* app = [NSApplication sharedApplication];
        app.activationPolicy = NSApplicationActivationPolicyAccessory;    // menu bar only, no Dock icon
        RBServerDelegate* d = [[RBServerDelegate alloc] init];
        app.delegate = d;
        [app run];
    }
    return workResult;
}
}  // namespace plat
