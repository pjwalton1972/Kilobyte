// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// iPad and iPhone: opening files with the system's document picker, and
// showing the app's own folder in the Files app.
#include "platform.h"
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <string>
#include <vector>

@interface KBPicker : NSObject <UIDocumentPickerDelegate>
@property (nonatomic) SDL_DialogFileCallback callback;
@property (nonatomic) void* userdata;
@end

static KBPicker* openPicker;     // kept until it answers

@implementation KBPicker
- (void)documentPicker:(UIDocumentPickerViewController*)controller didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    // Files from elsewhere (iCloud Drive, another app's folder) are opened in
    // place: access to them lasts while the app runs, so changes go back to them.
    std::vector<std::string> paths;
    for (NSURL* u in urls) {
        [u startAccessingSecurityScopedResource];
        paths.push_back(u.path.UTF8String);
    }
    std::vector<const char*> list;
    for (auto& p : paths) list.push_back(p.c_str());
    list.push_back(nullptr);
    self.callback(self.userdata, list.data(), -1);
    openPicker = nil;
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController*)controller {
    const char* none[] = {nullptr};
    self.callback(self.userdata, none, -1);
    openPicker = nil;
}
@end

static UIViewController* topController(SDL_Window* win) {
    UIWindow* w = (__bridge UIWindow*)SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, nullptr);
    UIViewController* vc = w.rootViewController;
    while (vc.presentedViewController) vc = vc.presentedViewController;
    return vc;
}

void kbShowOpenFileDialog(SDL_DialogFileCallback cb, void* ud, SDL_Window* win, const SDL_DialogFileFilter*, int,
                          const char* defaultLocation, bool allowMany) {
    UIViewController* vc = topController(win);
    if (!vc) { const char* none[] = {nullptr}; cb(ud, none, -1); return; }
    UIDocumentPickerViewController* p = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypeItem] asCopy:NO];
    p.allowsMultipleSelection = allowMany;
    if (defaultLocation && *defaultLocation) p.directoryURL = [NSURL fileURLWithPath:@(defaultLocation) isDirectory:YES];
    openPicker = [KBPicker new];
    openPicker.callback = cb;
    openPicker.userdata = ud;
    p.delegate = openPicker;
    [vc presentViewController:p animated:YES completion:nil];
}

void kbShowFolder(const std::string& path) {
    // shareddocuments:// opens the Files app at a folder of this app's
    NSString* p = [@(path.c_str()) stringByAddingPercentEncodingWithAllowedCharacters:NSCharacterSet.URLPathAllowedCharacterSet];
    NSURL* url = [NSURL URLWithString:[@"shareddocuments://" stringByAppendingString:p]];
    if (url) [UIApplication.sharedApplication openURL:url options:@{} completionHandler:nil];
}

void kbPrintPdf(const std::string& path, const std::string& title) {
    NSURL* url = [NSURL fileURLWithPath:@(path.c_str())];
    UIPrintInteractionController* pc = UIPrintInteractionController.sharedPrintController;
    UIPrintInfo* info = [UIPrintInfo printInfo];
    info.outputType = UIPrintInfoOutputGeneral;
    info.jobName = @(title.c_str());
    pc.printInfo = info;
    pc.printingItem = url;
    [pc presentAnimated:YES completionHandler:nil];
}

// (monitoring turned on once and left on: UIKit gives no level until it has been on a moment)
void kbBattery(int& percent, bool& charging, int& minutesLeft) {
    UIDevice* d = [UIDevice currentDevice];
    if (!d.batteryMonitoringEnabled) d.batteryMonitoringEnabled = YES;
    float level = d.batteryLevel;
    percent = level < 0 ? -1 : int(level * 100 + 0.5f);
    charging = d.batteryState == UIDeviceBatteryStateCharging || d.batteryState == UIDeviceBatteryStateFull;
    minutesLeft = -1;      // iOS doesn't say
}
