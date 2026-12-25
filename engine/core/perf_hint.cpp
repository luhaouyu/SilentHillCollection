// Adaptive Android Dynamic Performance Framework (ADPF) hint session.
// Inspired by Chakeyy/p5r-android's runtime/src/perf_hint.cpp: dynamically resolves
// APerformanceHintManager from libandroid.so via dlsym (Android 13-16 compatible,
// zero compile-time API bump) and reports per-frame work duration for both the
// game thread and Vulkan render thread so Mali/Adreno SoCs hold steady clocks.
#include "core/perf_hint.h"

#if defined(__ANDROID__)
#include <android/log.h>
#include <dlfcn.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <mutex>
#include <vector>
#endif

namespace br::perf {

#if defined(__ANDROID__)
namespace {

using GetManagerFn = void* (*)();
using CreateSessionFn = void* (*)(void*, const int32_t*, size_t, int64_t);
using ReportActualFn = int (*)(void*, int64_t);
using UpdateTargetFn = int (*)(void*, int64_t);
using CloseSessionFn = void (*)(void*);

struct AdpfApi {
    GetManagerFn get_manager = nullptr;
    CreateSessionFn create = nullptr;
    ReportActualFn report = nullptr;
    UpdateTargetFn update_target = nullptr;
    CloseSessionFn close = nullptr;
    bool ok = false;
};

const AdpfApi& GetApi() {
    static const AdpfApi api = [] {
        AdpfApi a;
        void* lib = dlopen("libandroid.so", RTLD_NOW);
        if (!lib) return a;
        auto find_sym = [&](const char* n1, const char* n2) -> void* {
            void* s = dlsym(lib, n1);
            return s ? s : (n2 ? dlsym(lib, n2) : nullptr);
        };
        a.get_manager = reinterpret_cast<GetManagerFn>(
            find_sym("APerformanceHint_getManager", "APerformanceHintManager_getInstance"));
        a.create = reinterpret_cast<CreateSessionFn>(
            find_sym("APerformanceHint_createSession", "APerformanceHintManager_createSession"));
        a.report = reinterpret_cast<ReportActualFn>(
            find_sym("APerformanceHint_reportActualWorkDuration", "APerformanceHintManager_reportActualWorkDuration"));
        a.update_target = reinterpret_cast<UpdateTargetFn>(
            find_sym("APerformanceHint_updateTargetWorkDuration", "APerformanceHintManager_updateTargetWorkDuration"));
        a.close = reinterpret_cast<CloseSessionFn>(
            find_sym("APerformanceHint_closeSession", "APerformanceHintManager_closeSession"));
        a.ok = a.get_manager && a.create && a.report && a.close;
        __android_log_print(ANDROID_LOG_INFO, "SHC-ADPF", "ADPF %s",
                            a.ok ? "active (libandroid.so resolved)" : "unavailable on this Android level");
        return a;
    }();
    return api;
}

std::mutex g_lock;
std::vector<int32_t> g_tids;
void* g_session = nullptr;
bool g_dirty = false;
int64_t g_target_ns = 16'666'667LL;

}  // namespace

void JoinThread() {
    if (!GetApi().ok) return;
    thread_local bool joined = false;
    if (joined) return;
    joined = true;
    int32_t tid = static_cast<int32_t>(syscall(SYS_gettid));
    std::lock_guard lk(g_lock);
    if (g_tids.size() < 8 && std::find(g_tids.begin(), g_tids.end(), tid) == g_tids.end()) {
        g_tids.push_back(tid);
        g_dirty = true;
    }
}

void ReportFrame(int64_t work_ns, int target_fps) {
    const AdpfApi& a = GetApi();
    if (!a.ok || work_ns <= 0) return;
    int64_t desired_ns = (target_fps >= 85) ? 11'111'111LL
                       : (target_fps > 0 && target_fps <= 35) ? 33'333'333LL
                       : 16'666'667LL;
    std::lock_guard lk(g_lock);
    if (g_dirty && !g_tids.empty()) {
        if (g_session) a.close(g_session);
        void* mgr = a.get_manager();
        g_target_ns = desired_ns;
        g_session = mgr ? a.create(mgr, g_tids.data(), g_tids.size(), g_target_ns) : nullptr;
        g_dirty = false;
        __android_log_print(ANDROID_LOG_INFO, "SHC-ADPF", "session %s (%zu threads, target %.2f ms)",
                            g_session ? "created" : "failed", g_tids.size(), double(g_target_ns) / 1e6);
    }
    if (!g_session) return;
    if (desired_ns != g_target_ns && a.update_target) {
        g_target_ns = desired_ns;
        a.update_target(g_session, g_target_ns);
    }
    int64_t clamped = std::clamp<int64_t>(work_ns, 1'000'000LL, 60'000'000LL);
    a.report(g_session, clamped);
}
#else
void JoinThread() {}
void ReportFrame(int64_t, int) {}
#endif

}  // namespace br::perf
