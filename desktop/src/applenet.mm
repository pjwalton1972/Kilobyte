// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Downloads on macOS, iPad and iPhone, with the system's own URL session.
#include "platform.h"
#import <Foundation/Foundation.h>

void kbDownload(const std::string& url, const std::string& path, std::function<void(bool, const std::string&)> done) {
    NSURL* from = [NSURL URLWithString:@(url.c_str())];
    std::string dest = path;
    auto finish = [done](bool ok, std::string err) { kbRunOnMainThread([done, ok, err] { done(ok, err); }); };
    if (!from) { finish(false, "a bad web address"); return; }
    NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:from];
    [req setValue:@"Kilobyte" forHTTPHeaderField:@"User-Agent"];
    NSURLSessionDownloadTask* t = [NSURLSession.sharedSession downloadTaskWithRequest:req
        completionHandler:^(NSURL* tmp, NSURLResponse* resp, NSError* error) {
            NSInteger status = [resp isKindOfClass:NSHTTPURLResponse.class] ? ((NSHTTPURLResponse*)resp).statusCode : 0;
            if (error || !tmp) { finish(false, error ? error.localizedDescription.UTF8String : "no file"); return; }
            if (status != 200) { finish(false, "the server answered " + std::to_string(long(status))); return; }
            NSURL* to = [NSURL fileURLWithPath:@(dest.c_str())];
            [NSFileManager.defaultManager removeItemAtURL:to error:nil];
            NSError* moveError = nil;
            if (![NSFileManager.defaultManager moveItemAtURL:tmp toURL:to error:&moveError]) {
                finish(false, moveError.localizedDescription.UTF8String);
                return;
            }
            finish(true, "");
        }];
    [t resume];
}
