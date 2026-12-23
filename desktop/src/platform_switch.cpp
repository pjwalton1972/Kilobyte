// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The platform calls for a Nintendo Switch running homebrew (libnx).
#include "core/background.h"
#include "platform.h"
#ifdef KB_SWITCH
#include <switch.h>
#include <curl/curl.h>
#include <cstdio>
#include <cstdlib>
#include <sys/stat.h>
#include <exception>

static bool romfs = false, sockets = false;

// ---- the log: sdmc:/switch/<app>/start.log, a fresh one each time. Each line
// is written and closed at once, so what's there after a crash is all of it.
static const char* const LOG = "sdmc:/switch/" APP_NAME "/start.log";
void kbStartLog(const char* step) {
    if (FILE* f = fopen(LOG, "a")) {
        fprintf(f, "%8llu ms  %s\n", static_cast<unsigned long long>(armTicksToNs(armGetSystemTick()) / 1000000), step);
        fclose(f);
    }
}
static void sdlLog(void*, int, SDL_LogPriority, const char* message) { kbStartLog(message); }

void kbFatal(const char* message) {
    kbStartLog(message);
    SDL_Quit();
    consoleInit(nullptr);
    printf("\n  " APP_NAME " couldn't start:\n\n  %s\n\n  (The log is %s)\n\n  Press + to close.\n", message, LOG);
    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        consoleUpdate(nullptr);
    }
    consoleExit(nullptr);
}

// A crash: where it was, as offsets into the program (for addr2line on the
// .elf), then on to the system's own crash report.
extern "C" {
extern char __start__[] __attribute__((visibility("hidden")));
alignas(16) u8 __nx_exception_stack[0x4000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);
void __libnx_exception_handler(ThreadExceptionDump* c) {
    char b[256];
    u64 base = u64(__start__);
    snprintf(b, sizeof b, "CRASH type %x at +%llx from +%llx, address %llx", unsigned(c->error_desc), static_cast<unsigned long long>(c->pc.x - base),
             static_cast<unsigned long long>(c->lr.x - base), static_cast<unsigned long long>(c->far.x));
    kbStartLog(b);
    u64 fp = c->fp.x;
    for (int i = 0; i < 24 && fp && !(fp & 7); i++) {
        MemoryInfo mi;
        u32 pi;
        if (R_FAILED(svcQueryMemory(&mi, &pi, fp)) || !(mi.perm & Perm_R)) break;
        u64 next = reinterpret_cast<u64*>(fp)[0], ret = reinterpret_cast<u64*>(fp)[1];
        snprintf(b, sizeof b, "  from +%llx", static_cast<unsigned long long>(ret - base));
        kbStartLog(b);
        if (next <= fp) break;
        fp = next;
    }
}
}

void kbSystemStart() {
    // An error nobody caught: say what in the log, and stop here for the
    // system's crash report (an ordinary exit would leave threads running in
    // memory that's been given back, and take the whole Switch down).
    std::set_terminate([] {
        try { if (std::exception_ptr e = std::current_exception()) std::rethrow_exception(e); kbStartLog("STOPPED: terminated"); }
        catch (const std::exception& e) { kbStartLog((std::string("STOPPED: ") + e.what()).c_str()); }
        catch (...) { kbStartLog("STOPPED: an unknown error"); }
        svcBreak(BreakReason_Panic, 0, 0);
        svcExitProcess();
    });
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/" APP_NAME, 0777);
    remove(LOG);
    kbStartLog(APP_NAME " " KILOBYTE_VERSION);
    SDL_SetLogOutputFunction(sdlLog, nullptr);
    char b[128];
    Result r = romfsInit();                            // the ROMs, discs and fonts, inside the .nro
    romfs = R_SUCCEEDED(r);
    snprintf(b, sizeof b, "files in the .nro: %s (%x)", romfs ? "ok" : "FAILED", unsigned(r));
    kbStartLog(b);
    r = socketInitializeDefault();
    sockets = R_SUCCEEDED(r);
    snprintf(b, sizeof b, "network: %s (%x)", sockets ? "ok" : "FAILED", unsigned(r));
    kbStartLog(b);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    appletLockExit();                                  // closed from the HOME menu: time to save first
}

void kbSystemEnd() {
    background::stop();                                // a download still going gives up; nothing may outlive the program
    curl_global_cleanup();
    if (sockets) socketExit();
    if (romfs) romfsExit();
    appletUnlockExit();
}

bool kbRightChooses() { return true; }
bool kbDocked() { return appletGetOperationMode() == AppletOperationMode_Console; }

#endif
