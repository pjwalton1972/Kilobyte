// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The platform calls for a PlayStation Vita running homebrew (vitasdk).
#include "core/background.h"
#include "platform.h"
#ifdef KB_VITA
#include <psp2/apputil.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/power.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>
#include <curl/curl.h>
#include <cstdio>
#include <exception>
#include <sys/stat.h>

// What the C library takes for malloc, and the main thread's stack.
extern "C" {
int _newlib_heap_size_user = 160 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 4 * 1024 * 1024;
}

extern "C" const char vitaPadding[VITA_PAD] __attribute__((used, retain)) = {1};        // (see CMakeLists.txt)

// ---- the log: ux0:data/<app>/start.log, a fresh one each time. Each line is
// written and closed at once, so what's there after a crash is all of it.
static const char* const LOG = "ux0:/data/" APP_NAME "/start.log";
void kbStartLog(const char* step) {
    if (FILE* f = fopen(LOG, "a")) {
        fprintf(f, "%8llu ms  %s\n", static_cast<unsigned long long>(sceKernelGetProcessTimeWide() / 1000), step);
        fclose(f);
    }
}
static void sdlLog(void*, int, SDL_LogPriority, const char* message) { kbStartLog(message); }

void kbFatal(const char* message) {
    kbStartLog(message);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, APP_NAME " couldn't start", message, nullptr);
}

static char netMemory[1024 * 1024];
static bool sockets = false, rightChooses = false;

void kbSystemStart() {
    std::set_terminate([] {
        try { if (std::exception_ptr e = std::current_exception()) std::rethrow_exception(e); kbStartLog("STOPPED: terminated"); }
        catch (const std::exception& e) { kbStartLog((std::string("STOPPED: ") + e.what()).c_str()); }
        catch (...) { kbStartLog("STOPPED: an unknown error"); }
        sceKernelExitProcess(1);
    });
    mkdir("ux0:/data", 0777);
    mkdir("ux0:/data/" APP_NAME, 0777);
    remove(LOG);
    kbStartLog(APP_NAME " " KILOBYTE_VERSION);
    SDL_SetLogOutputFunction(sdlLog, nullptr);
    char b[160];
    // as fast as a game may ask for (it starts at 333 MHz)
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    snprintf(b, sizeof b, "processor: %d MHz", scePowerGetArmClockFrequency());
    kbStartLog(b);
    // which button chooses, as the Vita is set up
    SceAppUtilInitParam ip;
    SceAppUtilBootParam bp;
    SDL_zero(ip);
    SDL_zero(bp);
    sceAppUtilInit(&ip, &bp);
    int enter = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &enter);
    rightChooses = enter == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE;
    kbStartLog(rightChooses ? "circle chooses" : "cross chooses");
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    SceNetInitParam np;
    SDL_zero(np);
    np.memory = netMemory;
    np.size = sizeof netMemory;
    int r = sceNetInit(&np), c = sceNetCtlInit();
    sockets = r >= 0;
    snprintf(b, sizeof b, "network: %s (%x %x)", sockets ? "ok" : "FAILED", unsigned(r), unsigned(c));
    kbStartLog(b);
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

void kbSystemEnd() {
    background::stop();                                // a download still going gives up
    curl_global_cleanup();
    if (sockets) { sceNetCtlTerm(); sceNetTerm(); }
    kbStartLog("closed");
}

void kbHelperProcessor(int which) {
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), which < 0 ? SCE_KERNEL_CPU_MASK_USER_ALL : SCE_KERNEL_CPU_MASK_USER_0 << which);
}
bool kbDocked() { return false; }
bool kbRightChooses() { return rightChooses; }
#endif
