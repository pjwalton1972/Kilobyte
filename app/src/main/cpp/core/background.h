// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Work done in the background, on a thread nobody waits for: downloads, the
// modem's calls. Everywhere but the Switch and the Vita that's a detached std::thread. The
// Switch's library has no detaching (std::thread::detach throws), gives threads
// small stacks, and takes the program's memory away as it closes, whatever is
// still running: so there each thread is kept, joined once it has finished, and
// all of them are joined before closing.
#pragma once
#include <functional>
#include <thread>
#if defined(__SWITCH__) || defined(__vita__) || defined(KB_KEPT_THREADS)
#include <atomic>
#include <list>
#include <mutex>
#include <pthread.h>
#endif
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#endif

namespace background {
#if defined(__SWITCH__) || defined(__vita__) || defined(KB_KEPT_THREADS)
struct Job { pthread_t thread{}; std::function<void()> work; std::atomic<bool> done{false}; };
inline std::mutex lock;
inline std::list<Job> jobs;
inline std::atomic<bool> closing{false};        // long work gives up when it sees this

inline void tidy(bool all) {
    std::list<Job> finished;
    {
        std::lock_guard<std::mutex> g(lock);
        for (auto it = jobs.begin(); it != jobs.end();) {
            auto next = std::next(it);
            if (all || it->done) finished.splice(finished.end(), jobs, it);
            it = next;
        }
    }
    for (auto& j : finished) pthread_join(j.thread, nullptr);
}

// False if there's no memory for a thread.
inline bool run(std::function<void()> work) {
    tidy(false);
    std::lock_guard<std::mutex> g(lock);
    if (closing) return false;
    jobs.emplace_back();
    Job& j = jobs.back();
    j.work = std::move(work);
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 512 * 1024);
    int rc = pthread_create(&j.thread, &a, [](void* p) -> void* {
        Job* j = static_cast<Job*>(p);
#ifdef __vita__
        // The third processor: the first draws and the second has the computer,
        // and a thread here isn't interrupted for another as important.
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2);
        sceKernelChangeThreadPriority(sceKernelGetThreadId(), 180);
#endif
        j->work();
        j->work = nullptr;
        j->done = true;
        return nullptr;
    }, &j);
    pthread_attr_destroy(&a);
    if (rc != 0) { jobs.pop_back(); return false; }
    return true;
}

// Before the program closes: ask the work to stop, and wait for it.
inline void stop() { closing = true; tidy(true); }
inline bool stopping() { return closing; }
#else
inline bool run(std::function<void()> work) { std::thread(std::move(work)).detach(); return true; }
inline void stop() {}
inline bool stopping() { return false; }
#endif
}  // namespace background
