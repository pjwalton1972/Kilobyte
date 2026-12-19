// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What differs between the systems the desktop app builds for: macOS, iOS
// (iPad and iPhone), Windows and Linux. __APPLE__ is true on both Apple
// systems, so the code tests KB_MACOS or KB_IOS instead.
#pragma once
#include "product.h"
#include <SDL3/SDL.h>
#include <cstring>
#include <functional>
#include <string>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IOS || TARGET_OS_SIMULATOR
#define KB_IOS 1
#else
#define KB_MACOS 1
#endif
#endif
#ifdef KB_IOS
#define KB_TOUCH 1   // a touch screen: no mouse capture, no full screen toggle, no Quit
#else
#define KB_TOUCH 0
#endif

// Opening files: SDL's dialog, or on iOS the system's document picker (the
// files stay where they are, so disks are written back to them).
void kbShowOpenFileDialog(SDL_DialogFileCallback cb, void* ud, SDL_Window* win, const SDL_DialogFileFilter* filters,
                          int nfilters, const char* defaultLocation, bool allowMany);
// Fetch a web address into a file in the background, then call done(ok,
// error) on the main thread (from kbRunMainThreadWork). The file appears only
// when the whole of it has arrived.
void kbDownload(const std::string& url, const std::string& path, std::function<void(bool, const std::string&)> done);
// Fetch a web address into a file now, on a worker thread (never the main
// one): with etag, only if it changed since (304). Returns the HTTP status,
// or 0 when it couldn't be fetched; the file appears only when all of it has
// arrived, and newEtag is the server's ETag for it.
int kbFetch(const std::string& url, const std::string& path, const std::string& etag, std::string& newEtag);
// Work for the main thread from other threads: kbRunOnMainThread queues it,
// kbRunMainThreadWork (once a frame) does it.
void kbRunOnMainThread(std::function<void()> fn);
void kbRunMainThreadWork();
// Show a folder in the Finder, Explorer, a file manager, or the Files app.
void kbShowFolder(const std::string& path);
// Print a PDF: the system's print sheet on iOS; elsewhere it opens in the PDF
// viewer, which prints it.
void kbPrintPdf(const std::string& path, const std::string& title);
// The battery: percent (-1: none, or not known yet), charging, and minutes
// left on battery (-1 when not known).
void kbBattery(int& percent, bool& charging, int& minutesLeft);

// The computers this build leaves out (iPad and iPhone: the business
// computers, as on Android phones), as "family,family".
#ifndef KILOBYTE_HIDDEN
#define KILOBYTE_HIDDEN ""
#endif
inline bool hiddenFamily(const char* family) {
    if (!family) return false;
    std::string only = std::string(",") + APP_ONLY + ",";               // RetroBeeb: the BBC family alone
    if (only != ",," && only.find("," + std::string(family) + ",") == std::string::npos) return true;
    std::string list = std::string(",") + KILOBYTE_HIDDEN + ",";
    return list.find("," + std::string(family) + ",") != std::string::npos;
}
