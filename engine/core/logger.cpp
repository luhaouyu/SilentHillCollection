// Advanced dual-sink + crash-safe diagnostic logger replacing SDK core/log.cpp:
//  - Writes to <project_dir>/silenthill2.log + rotated logs/silenthill2_NNN.log
//  - Mirrors to Android logcat (tag "SH2Recomp")
//  - Installs ARM64-safe signal/terminate crash handlers with guest_va + register + unwind backtrace
//    dumped to both silenthill2.log and logs/crash_latest.log
#include "core/logger.h"
#include "core/config.h"
#include "core/log.h"
#include "kernel/memory.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <dlfcn.h>
#include <exception>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <pthread.h>
#include <sys/syscall.h>
#include <thread>
#include <ucontext.h>
#include <unistd.h>
#include <unwind.h>
#include <vector>

#ifdef __ANDROID__
#include <android/api-level.h>
#include <android/log.h>
#include <sys/system_properties.h>
#endif

namespace fs = std::filesystem;

#ifdef SH_GAME_SH4
constexpr const char* kLogPrefix = "silenthill4";
#elif defined(SH_GAME_SH3_PC)
constexpr const char* kLogPrefix = "silenthill3";
#else
constexpr const char* kLogPrefix = "silenthill2";
#endif

namespace {
std::mutex g_log_mutex;
FILE* g_latest_file = nullptr;
FILE* g_archive_file = nullptr;
int g_latest_fd = -1;
fs::path g_project_dir;
std::string g_latest_path;
std::string g_crash_path;
std::string g_freeze_path;
char g_crash_path_buf[512] = {};
char g_freeze_path_buf[512] = {};
std::atomic<bool> g_verbose{true};
std::atomic<bool> g_crash_installed{false};
std::atomic<bool> g_in_crash{false};
std::atomic<bool> g_foreground{true};
auto g_boot_time = std::chrono::steady_clock::now();
auto g_last_flush = std::chrono::steady_clock::now();

// Lock-free crash & freeze breadcrumbs
char g_stage_buf[64] = "init";
char g_last_file_buf[256] = "(none)";
char g_last_gfx_buf[256] = "(none)";
std::atomic<uint32_t> g_last_presents{0};
std::atomic<int64_t> g_last_present_ms{0};
std::atomic<int> g_game_tid{0};
std::atomic<uint64_t> g_log_lines{0};
std::atomic<uint64_t> g_warn_count{0};
std::atomic<uint64_t> g_err_count{0};

// Watchdog -> SIGUSR2 sampler handoff (one target thread at a time)
std::atomic<int> g_freeze_target_tid{0};
std::atomic<int> g_freeze_fd{-1};
std::atomic<int> g_freeze_done{1};

inline int64_t SteadyNowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

inline int CurrentTid() {
#ifdef SYS_gettid
    return static_cast<int>(::syscall(SYS_gettid));
#else
    return static_cast<int>(::getpid());
#endif
}

// Alternate stack so stack-overflow SIGSEGV can still produce a crash report
alignas(16) unsigned char g_sig_stack[65536];

constexpr int kMaxArchives = 20;

void CopyBreadcrumb(char* dst, size_t cap, const char* src) {
    if (!src || cap == 0) return;
    size_t i = 0;
    for (; i + 1 < cap && src[i] != '\0' && src[i] != '\n' && src[i] != '\r'; ++i) {
        dst[i] = src[i];
    }
    dst[i] = '\0';
}

int ParseArchiveNum(const fs::path& p, const std::string& prefix) {
    std::string name = p.filename().string();
    if (p.extension() != ".log" || name.size() <= prefix.size() + 1) return 0;
    if (name.compare(0, prefix.size() + 1, prefix + "_") != 0) return 0;
    return std::atoi(name.c_str() + prefix.size() + 1);
}

std::string ToLowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

void WriteRawBoth(int fd1, int fd2, const char* s, size_t len, bool is_fatal = true) {
    if (fd1 >= 0) (void)::write(fd1, s, len);
    if (fd2 >= 0) (void)::write(fd2, s, len);
#ifdef __ANDROID__
    if (len > 0) {
        char tmp[512];
        size_t n = std::min(len, sizeof(tmp) - 1);
        std::memcpy(tmp, s, n);
        tmp[n] = '\0';
        __android_log_print(is_fatal ? ANDROID_LOG_FATAL : ANDROID_LOG_WARN, "SH2Recomp", "%s", tmp);
    }
#else
    (void)is_fatal;
    (void)::write(STDERR_FILENO, s, len);
#endif
}

struct UnwindCtx {
    uintptr_t frames[48];
    int count = 0;
};

_Unwind_Reason_Code UnwindCallback(struct _Unwind_Context* ctx, void* arg) {
    auto* u = static_cast<UnwindCtx*>(arg);
    uintptr_t pc = _Unwind_GetIP(ctx);
    if (pc && u->count < 48) {
        u->frames[u->count++] = pc;
    }
    return u->count >= 48 ? _URC_END_OF_STACK : _URC_NO_REASON;
}

const char* SignalName(int sig) {
    switch (sig) {
        case SIGSEGV: return "SIGSEGV";
        case SIGBUS:  return "SIGBUS";
        case SIGABRT: return "SIGABRT";
        case SIGILL:  return "SIGILL";
        case SIGFPE:  return "SIGFPE";
        default:      return "SIGNAL";
    }
}

void CrashSignalHandler(int sig, siginfo_t* info, void* uctx_void) {
    if (g_in_crash.exchange(true)) {
        _exit(128 + sig);
    }

    int crash_fd = -1;
    if (g_crash_path_buf[0] != '\0') {
        crash_fd = ::open(g_crash_path_buf, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    }
    int log_fd = g_latest_fd;

    char buf[1024];
    auto emit = [&](const char* fmt, ...) {
        va_list ap;
        va_start(ap, fmt);
        int n = std::vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        if (n > 0) WriteRawBoth(log_fd, crash_fd, buf, static_cast<size_t>(std::min(n, static_cast<int>(sizeof(buf) - 1))));
    };

    uintptr_t fault = info ? reinterpret_cast<uintptr_t>(info->si_addr) : 0;
    uintptr_t guest_base = reinterpret_cast<uintptr_t>(mem::Base());
    bool in_guest = (guest_base != 0 && fault >= guest_base && fault < guest_base + 0x100000000ULL);
    uint32_t guest_va = in_guest ? static_cast<uint32_t>(fault - guest_base) : 0;

    emit("\n================ [CRASH] NATIVE SIGNAL CAUGHT ================\n");
    emit("[CRASH] signal=%s (%d) si_code=%d si_addr=0x%llx\n",
         SignalName(sig), sig, info ? info->si_code : 0, static_cast<unsigned long long>(fault));
    if (in_guest) {
        emit("[CRASH] guest_va=0x%08X (guest_base=0x%llx)\n",
             guest_va, static_cast<unsigned long long>(guest_base));
    } else {
        emit("[CRASH] host fault outside guest 4GB space (guest_base=0x%llx)\n",
             static_cast<unsigned long long>(guest_base));
    }
    emit("[CRASH] stage=%s | presents=%u | warns=%llu | errs=%llu\n",
         g_stage_buf, g_last_presents.load(std::memory_order_relaxed),
         static_cast<unsigned long long>(g_warn_count.load(std::memory_order_relaxed)),
         static_cast<unsigned long long>(g_err_count.load(std::memory_order_relaxed)));
    emit("[CRASH] last_file=%s\n", g_last_file_buf);
    emit("[CRASH] last_gfx=%s\n", g_last_gfx_buf);

#if defined(__aarch64__)
    if (uctx_void) {
        const auto* uc = static_cast<const ucontext_t*>(uctx_void);
        const auto& mc = uc->uc_mcontext;
        emit("[CRASH] arm64 pc=0x%016llx lr=0x%016llx sp=0x%016llx fp=0x%016llx\n",
             static_cast<unsigned long long>(mc.pc),
             static_cast<unsigned long long>(mc.regs[30]),
             static_cast<unsigned long long>(mc.sp),
             static_cast<unsigned long long>(mc.regs[29]));
        emit("[CRASH] x0=0x%llx x1=0x%llx x2=0x%llx x3=0x%llx\n",
             static_cast<unsigned long long>(mc.regs[0]),
             static_cast<unsigned long long>(mc.regs[1]),
             static_cast<unsigned long long>(mc.regs[2]),
             static_cast<unsigned long long>(mc.regs[3]));
        emit("[CRASH] x4=0x%llx x5=0x%llx x6=0x%llx x7=0x%llx\n",
             static_cast<unsigned long long>(mc.regs[4]),
             static_cast<unsigned long long>(mc.regs[5]),
             static_cast<unsigned long long>(mc.regs[6]),
             static_cast<unsigned long long>(mc.regs[7]));
    }
#else
    (void)uctx_void;
#endif

    emit("[CRASH] backtrace:\n");
    UnwindCtx u{};
    _Unwind_Backtrace(UnwindCallback, &u);
    for (int i = 0; i < u.count; ++i) {
        Dl_info dli{};
        if (dladdr(reinterpret_cast<void*>(u.frames[i]), &dli)) {
            const char* lib = dli.dli_fname ? dli.dli_fname : "?";
            const char* slash = std::strrchr(lib, '/');
            if (slash) lib = slash + 1;
            uintptr_t lib_off = u.frames[i] - reinterpret_cast<uintptr_t>(dli.dli_fbase);
            if (dli.dli_sname) {
                uintptr_t sym_off = u.frames[i] - reinterpret_cast<uintptr_t>(dli.dli_saddr);
                emit("  #%02d %s+0x%llx (%s+0x%llx)\n", i, lib,
                     static_cast<unsigned long long>(lib_off), dli.dli_sname,
                     static_cast<unsigned long long>(sym_off));
            } else {
                emit("  #%02d %s+0x%llx (0x%llx)\n", i, lib,
                     static_cast<unsigned long long>(lib_off),
                     static_cast<unsigned long long>(u.frames[i]));
            }
        } else {
            emit("  #%02d 0x%llx\n", i, static_cast<unsigned long long>(u.frames[i]));
        }
    }
    emit("==============================================================\n");

    if (log_fd >= 0) ::fsync(log_fd);
    if (crash_fd >= 0) {
        ::fsync(crash_fd);
        ::close(crash_fd);
    }

    // Re-raise default handler so Android tombstones / debuggerd still see the crash cleanly
    std::signal(sig, SIG_DFL);
    ::raise(sig);
    _exit(128 + sig);
}

void FreezeSampleHandler(int /*sig*/, siginfo_t* /*info*/, void* uctx_void) {
    if (CurrentTid() != g_freeze_target_tid.load(std::memory_order_acquire)) return;
    if (g_freeze_done.load(std::memory_order_acquire) != 0) return;

    int log_fd = g_latest_fd;
    int freeze_fd = g_freeze_fd.load(std::memory_order_acquire);
    char buf[512];
    auto emit = [&](const char* fmt, ...) {
        va_list ap;
        va_start(ap, fmt);
        int n = std::vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        if (n > 0) {
            WriteRawBoth(log_fd, freeze_fd, buf,
                         static_cast<size_t>(std::min(n, static_cast<int>(sizeof(buf) - 1))), false);
        }
    };

#if defined(__aarch64__)
    if (uctx_void) {
        const auto* uc = static_cast<const ucontext_t*>(uctx_void);
        const auto& mc = uc->uc_mcontext;
        emit("  arm64 pc=0x%016llx lr=0x%016llx sp=0x%016llx fp=0x%016llx\n",
             static_cast<unsigned long long>(mc.pc),
             static_cast<unsigned long long>(mc.regs[30]),
             static_cast<unsigned long long>(mc.sp),
             static_cast<unsigned long long>(mc.regs[29]));
        emit("  x0=0x%llx x1=0x%llx x2=0x%llx x3=0x%llx\n",
             static_cast<unsigned long long>(mc.regs[0]),
             static_cast<unsigned long long>(mc.regs[1]),
             static_cast<unsigned long long>(mc.regs[2]),
             static_cast<unsigned long long>(mc.regs[3]));
    }
#else
    (void)uctx_void;
#endif

    UnwindCtx u{};
    _Unwind_Backtrace(UnwindCallback, &u);
    int limit = std::min(u.count, 32);
    for (int i = 0; i < limit; ++i) {
        Dl_info dli{};
        if (dladdr(reinterpret_cast<void*>(u.frames[i]), &dli)) {
            const char* lib = dli.dli_fname ? dli.dli_fname : "?";
            const char* slash = std::strrchr(lib, '/');
            if (slash) lib = slash + 1;
            uintptr_t lib_off = u.frames[i] - reinterpret_cast<uintptr_t>(dli.dli_fbase);
            if (dli.dli_sname) {
                uintptr_t sym_off = u.frames[i] - reinterpret_cast<uintptr_t>(dli.dli_saddr);
                emit("  #%02d %s+0x%llx (%s+0x%llx)\n", i, lib,
                     static_cast<unsigned long long>(lib_off), dli.dli_sname,
                     static_cast<unsigned long long>(sym_off));
            } else {
                emit("  #%02d %s+0x%llx (0x%llx)\n", i, lib,
                     static_cast<unsigned long long>(lib_off),
                     static_cast<unsigned long long>(u.frames[i]));
            }
        } else {
            emit("  #%02d 0x%llx\n", i, static_cast<unsigned long long>(u.frames[i]));
        }
    }
    g_freeze_done.store(1, std::memory_order_release);
}

void CaptureFreezeSnapshot(int sample_num, int64_t stalled_ms, uint32_t presents) {
    int freeze_fd = -1;
    if (g_freeze_path_buf[0] != '\0') {
        int flags = O_CREAT | O_WRONLY | (sample_num == 1 ? O_TRUNC : O_APPEND);
        freeze_fd = ::open(g_freeze_path_buf, flags, 0644);
    }
    int log_fd = g_latest_fd;

    char hdr[1024];
    auto emit_hdr = [&](const char* fmt, ...) {
        va_list ap;
        va_start(ap, fmt);
        int n = std::vsnprintf(hdr, sizeof(hdr), fmt, ap);
        va_end(ap);
        if (n > 0) {
            WriteRawBoth(log_fd, freeze_fd, hdr,
                         static_cast<size_t>(std::min(n, static_cast<int>(sizeof(hdr) - 1))), false);
        }
    };

    emit_hdr("\n================ [FREEZE] WATCHDOG SAMPLE #%d (stalled=%.1fs) ================\n",
             sample_num, stalled_ms / 1000.0);
    emit_hdr("[FREEZE] stage=%s | presents=%u | warns=%llu | errs=%llu\n",
             g_stage_buf, presents,
             static_cast<unsigned long long>(g_warn_count.load(std::memory_order_relaxed)),
             static_cast<unsigned long long>(g_err_count.load(std::memory_order_relaxed)));
    emit_hdr("[FREEZE] last_file=%s\n", g_last_file_buf);
    emit_hdr("[FREEZE] last_gfx=%s\n", g_last_gfx_buf);

    int my_tid = CurrentTid();
    int game_tid = g_game_tid.load(std::memory_order_relaxed);
    struct TargetThread {
        int prio;
        int tid;
        std::string name;
    };
    std::vector<TargetThread> targets;

    if (DIR* dir = ::opendir("/proc/self/task")) {
        while (struct dirent* ent = ::readdir(dir)) {
            if (!std::isdigit(static_cast<unsigned char>(ent->d_name[0]))) continue;
            int tid = std::atoi(ent->d_name);
            if (tid <= 0 || tid == my_tid) continue;
            std::string comm;
            std::ifstream cf(std::string("/proc/self/task/") + ent->d_name + "/comm");
            if (cf) std::getline(cf, comm);
            while (!comm.empty() && (comm.back() == '\n' || comm.back() == '\r')) comm.pop_back();
            int prio = -1;
            if (tid == game_tid) prio = 0;
            else if (comm == "render") prio = 1;
            else if (comm.rfind("guest", 0) == 0) prio = 2;
            else if (comm == "dsound") prio = 3;
            if (prio >= 0) targets.push_back({prio, tid, comm.empty() ? "?" : comm});
        }
        ::closedir(dir);
    }
    std::sort(targets.begin(), targets.end(), [](const TargetThread& a, const TargetThread& b) {
        return a.prio != b.prio ? a.prio < b.prio : a.tid < b.tid;
    });

    pid_t pid = ::getpid();
    g_freeze_fd.store(freeze_fd, std::memory_order_release);
    for (const auto& t : targets) {
        emit_hdr("--- Thread tid=%d (%s)%s ---\n", t.tid, t.name.c_str(),
                 t.tid == game_tid ? " [MAIN GAME]" : "");
        g_freeze_done.store(0, std::memory_order_release);
        g_freeze_target_tid.store(t.tid, std::memory_order_release);
#ifdef SYS_tgkill
        if (::syscall(SYS_tgkill, pid, t.tid, SIGUSR2) == 0) {
            for (int w = 0; w < 125 && g_freeze_done.load(std::memory_order_acquire) == 0; ++w) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            if (g_freeze_done.load(std::memory_order_acquire) == 0) {
                emit_hdr("  (thread did not respond to SIGUSR2 within 250ms)\n");
            }
        } else {
            emit_hdr("  (tgkill failed)\n");
        }
#endif
        g_freeze_target_tid.store(0, std::memory_order_release);
        g_freeze_done.store(1, std::memory_order_release);
    }
    g_freeze_fd.store(-1, std::memory_order_release);
    emit_hdr("=========================================================================\n");

    if (log_fd >= 0) ::fsync(log_fd);
    if (freeze_fd >= 0) {
        ::fsync(freeze_fd);
        ::close(freeze_fd);
    }
}

void FreezeWatchdogLoop() {
    pthread_setname_np(pthread_self(), "watchdog");
    int samples_taken = 0;
    uint32_t stalled_present = 0;
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if (g_in_crash.load(std::memory_order_relaxed)) break;
        if (!g_foreground.load(std::memory_order_relaxed)) {
            samples_taken = 0;
            continue;
        }
        uint32_t cur_p = g_last_presents.load(std::memory_order_relaxed);
        int64_t last_ms = g_last_present_ms.load(std::memory_order_relaxed);
        if (cur_p == 0 || last_ms == 0) {
            samples_taken = 0;
            continue;
        }
        if (cur_p != stalled_present) {
            stalled_present = cur_p;
            samples_taken = 0;
            continue;
        }
        int64_t stalled_ms = SteadyNowMs() - last_ms;
        if (stalled_ms < 4000) {
            samples_taken = 0;
            continue;
        }
        if (samples_taken < 3 && stalled_ms >= 4000 + samples_taken * 2000) {
            ++samples_taken;
            CaptureFreezeSnapshot(samples_taken, stalled_ms, cur_p);
        }
    }
}

void TerminateHandler() {
    const char* what = "unknown C++ exception";
    if (auto ex = std::current_exception()) {
        try {
            std::rethrow_exception(ex);
        } catch (const std::exception& e) {
            what = e.what();
        } catch (...) {
            what = "non-std C++ exception";
        }
    }
    LOGE("[CRASH] std::terminate invoked: %s (stage=%s, presents=%u, last_file=%s)",
         what, g_stage_buf, g_last_presents.load(std::memory_order_relaxed), g_last_file_buf);
    logx::Flush();
    std::abort();
}

void WriteSessionBannerLocked() {
    char banner[1024];
#ifdef __ANDROID__
    char model[PROP_VALUE_MAX] = {};
    char brand[PROP_VALUE_MAX] = {};
    char hw[PROP_VALUE_MAX] = {};
    char plat[PROP_VALUE_MAX] = {};
    __system_property_get("ro.product.manufacturer", brand);
    __system_property_get("ro.product.model", model);
    __system_property_get("ro.hardware", hw);
    __system_property_get("ro.board.platform", plat);
    int api = android_get_device_api_level();
    int n = std::snprintf(banner, sizeof(banner),
        "=== Silent Hill 2: Restless Dreams Android Port (Advanced Diagnostic Log) ===\n"
        "Build: %s %s | ABI: arm64-v8a | XDK: 3925 (D3D8 3925 / XAPILIB 3911 / DSOUND 3936)\n"
        "Device: %s %s | SoC: %s / %s | Android API: %d\n"
        "Log: %s | CrashLog: %s\n"
        "=============================================================================\n",
        __DATE__, __TIME__, brand, model, hw, plat, api, g_latest_path.c_str(), g_crash_path.c_str());
#else
    int n = std::snprintf(banner, sizeof(banner),
        "=== Silent Hill 2: Restless Dreams (Advanced Diagnostic Log) ===\n"
        "Build: %s %s | Host: Linux | XDK: 3925\n"
        "Log: %s | CrashLog: %s\n"
        "================================================================\n",
        __DATE__, __TIME__, g_latest_path.c_str(), g_crash_path.c_str());
#endif
    if (n > 0) {
        size_t len = static_cast<size_t>(std::min(n, static_cast<int>(sizeof(banner) - 1)));
        if (g_latest_file) { std::fwrite(banner, 1, len, g_latest_file); std::fflush(g_latest_file); }
        if (g_archive_file) { std::fwrite(banner, 1, len, g_archive_file); std::fflush(g_archive_file); }
    }
}

void OpenSinksLocked(const fs::path& base_dir, const std::string& prefix) {
    if (g_latest_file) { std::fclose(g_latest_file); g_latest_file = nullptr; g_latest_fd = -1; }
    if (g_archive_file) { std::fclose(g_archive_file); g_archive_file = nullptr; }

    std::error_code ec;
    fs::create_directories(base_dir, ec);
    fs::path logs_sub = base_dir / "logs";
    fs::create_directories(logs_sub, ec);

    g_project_dir = base_dir;
    g_latest_path = (base_dir / (prefix + ".log")).string();
    g_crash_path = (logs_sub / "crash_latest.log").string();
    g_freeze_path = (logs_sub / "freeze_latest.log").string();
    CopyBreadcrumb(g_crash_path_buf, sizeof(g_crash_path_buf), g_crash_path.c_str());
    CopyBreadcrumb(g_freeze_path_buf, sizeof(g_freeze_path_buf), g_freeze_path.c_str());

    g_latest_file = std::fopen(g_latest_path.c_str(), "w");
    g_latest_fd = g_latest_file ? fileno(g_latest_file) : -1;

    std::vector<std::pair<int, fs::path>> runs;
    for (const auto& entry : fs::directory_iterator(logs_sub, ec)) {
        if (int n = ParseArchiveNum(entry.path(), prefix)) runs.emplace_back(n, entry.path());
    }
    std::sort(runs.begin(), runs.end());
    for (size_t i = 0; i + kMaxArchives <= runs.size(); ++i) fs::remove(runs[i].second, ec);

    char arch_name[128];
    std::snprintf(arch_name, sizeof(arch_name), "%s_%03d.log", prefix.c_str(), runs.empty() ? 1 : runs.back().first + 1);
    fs::path arch_path = logs_sub / arch_name;
    g_archive_file = std::fopen(arch_path.c_str(), "w");

    WriteSessionBannerLocked();
}
}  // namespace

namespace br::logger {

void Initialize(const fs::path& project_dir) {
    std::lock_guard<std::mutex> lk(g_log_mutex);
    OpenSinksLocked(project_dir, kLogPrefix);
}

void InstallCrashHandlers() {
    if (g_crash_installed.exchange(true)) return;
    stack_t ss{};
    ss.ss_sp = g_sig_stack;
    ss.ss_size = sizeof(g_sig_stack);
    ss.ss_flags = 0;
    ::sigaltstack(&ss, nullptr);

    struct sigaction sa{};
    sa.sa_sigaction = CrashSignalHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    const int sigs[] = {SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE};
    for (int s : sigs) ::sigaction(s, &sa, nullptr);

    struct sigaction fsa{};
    fsa.sa_sigaction = FreezeSampleHandler;
    sigemptyset(&fsa.sa_mask);
    fsa.sa_flags = SA_SIGINFO | SA_RESTART;
    ::sigaction(SIGUSR2, &fsa, nullptr);

    std::set_terminate(TerminateHandler);
    std::thread(FreezeWatchdogLoop).detach();
}

void SetVerbose(bool enabled) { g_verbose.store(enabled, std::memory_order_relaxed); }
bool IsVerbose() { return g_verbose.load(std::memory_order_relaxed); }

void SetStage(const char* stage) { CopyBreadcrumb(g_stage_buf, sizeof(g_stage_buf), stage); }
void SetForeground(bool foreground) {
    g_foreground.store(foreground, std::memory_order_relaxed);
    if (foreground) g_last_present_ms.store(SteadyNowMs(), std::memory_order_relaxed);
}
void NotePresent(uint32_t presents) {
    g_last_presents.store(presents, std::memory_order_relaxed);
    g_last_present_ms.store(SteadyNowMs(), std::memory_order_relaxed);
    if (g_game_tid.load(std::memory_order_relaxed) == 0) {
        g_game_tid.store(CurrentTid(), std::memory_order_relaxed);
    }
}

std::string ActiveLogPath() {
    std::lock_guard<std::mutex> lk(g_log_mutex);
    return g_latest_path;
}

std::string CrashLogPath() {
    std::lock_guard<std::mutex> lk(g_log_mutex);
    return g_crash_path;
}

std::string FreezeLogPath() {
    std::lock_guard<std::mutex> lk(g_log_mutex);
    return g_freeze_path;
}

std::string ReadTail(int max_lines) {
    return ReadFilteredTail(max_lines, "ALL");
}

std::string ReadFilteredTail(int max_lines, const std::string& filter) {
    std::string mode = ToLowerAscii(filter);
    if (mode == "crash") {
        std::string out;
        std::string fpath = FreezeLogPath();
        std::ifstream fin(fpath);
        if (fin) {
            out += "--- Freeze Watchdog Log (" + fpath + ") ---\n";
            out.append((std::istreambuf_iterator<char>(fin)), std::istreambuf_iterator<char>());
            out += "\n";
        }
        std::string cpath = CrashLogPath();
        std::ifstream cin(cpath);
        if (cin) {
            out += "--- Native Crash Log (" + cpath + ") ---\n";
            out.append((std::istreambuf_iterator<char>(cin)), std::istreambuf_iterator<char>());
        }
        fs::path jpath;
        {
            std::lock_guard<std::mutex> lk(g_log_mutex);
            if (!g_project_dir.empty()) jpath = g_project_dir / "logs" / "java_crash_latest.log";
        }
        if (!jpath.empty()) {
            std::ifstream jin(jpath);
            if (jin) {
                out += "\n--- Java Crash Log (" + jpath.string() + ") ---\n";
                out.append((std::istreambuf_iterator<char>(jin)), std::istreambuf_iterator<char>());
            }
        }
        return out.empty() ? "No crash or freeze reports recorded yet (logs/crash_latest.log)." : out;
    }

    std::string path = ActiveLogPath();
    if (path.empty()) return "Log not initialized yet.";
    logx::Flush();
    std::ifstream in(path);
    if (!in) return "Unable to open log: " + path;

    std::deque<std::string> q;
    std::string line;
    while (std::getline(in, line)) {
        bool keep = true;
        if (mode == "err") {
            keep = (line.find("[ERR]") != std::string::npos ||
                    line.find("[WRN]") != std::string::npos ||
                    line.find("[CRASH]") != std::string::npos ||
                    line.find("[FREEZE]") != std::string::npos);
        } else if (mode == "d3d") {
            std::string low = ToLowerAscii(line);
            keep = (low.find("d3d") != std::string::npos ||
                    low.find("vulkan") != std::string::npos ||
                    low.find("renderer") != std::string::npos ||
                    low.find("shader") != std::string::npos ||
                    low.find("vk") != std::string::npos);
        } else if (mode == "fs") {
            std::string low = ToLowerAscii(line);
            keep = (low.find("open ") != std::string::npos ||
                    low.find("files:") != std::string::npos ||
                    low.find("storage:") != std::string::npos ||
                    low.find("iso") != std::string::npos ||
                    low.find("xbe") != std::string::npos);
        }
        if (!keep) continue;
        q.push_back(std::move(line));
        if (static_cast<int>(q.size()) > max_lines) q.pop_front();
    }
    std::string out;
    for (const auto& l : q) {
        out += l;
        out += '\n';
    }
    return out.empty() ? "(no matching log lines for filter: " + filter + ")" : out;
}

std::string ExportDiagnosticSnapshot() {
    logx::Flush();
    fs::path out_path;
    {
        std::lock_guard<std::mutex> lk(g_log_mutex);
        if (g_project_dir.empty()) return "";
        out_path = g_project_dir / "logs" / "sh2_diag_snapshot.log";
    }
    std::ofstream out(out_path);
    if (!out) return "";

    const auto& cfg = br::config::Current();
    const auto& tel = br::config::Telemetry();
    out << "=== SILENT HILL 2: RESTLESS DREAMS DIAGNOSTIC SNAPSHOT ===\n";
    out << "Stage: " << g_stage_buf << "\n";
    out << "Telemetry: fps=" << tel.fps.load() << " sim_fps=" << tel.sim_fps.load()
        << " frame_ms=" << tel.frame_ms.load() << " presented=" << tel.frames_presented.load()
        << " d3d_presents=" << g_last_presents.load() << "\n";
    out << "Counters: lines=" << g_log_lines.load() << " warns=" << g_warn_count.load()
        << " errs=" << g_err_count.load() << "\n";
    out << "Config: scale=" << cfg.render_scale << "% aspect=" << cfg.aspect_mode
        << " fps_limit=" << cfg.fps_limit << " vsync=" << cfg.vsync
        << " frame_skip=" << cfg.frame_skip << " aniso=" << cfg.anisotropy
        << " vol=" << cfg.master_volume << "% verbose=" << cfg.verbose_log << "\n";
    out << "LastFile: " << g_last_file_buf << "\n";
    out << "LastGfx:  " << g_last_gfx_buf << "\n\n";

    out << "--- CRASH REPORTS ---\n" << ReadFilteredTail(200, "crash") << "\n\n";
    out << "--- RECENT ERRORS & WARNINGS ---\n" << ReadFilteredTail(100, "err") << "\n\n";
    out << "--- LAST 400 LOG LINES ---\n" << ReadFilteredTail(400, "all") << "\n";
    out.flush();
    return out_path.string();
}

void ClearLogs() {
    std::lock_guard<std::mutex> lk(g_log_mutex);
    if (g_project_dir.empty()) return;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(g_project_dir / "logs", ec)) {
        if (entry.path().extension() == ".log") fs::remove(entry.path(), ec);
    }
    g_warn_count.store(0, std::memory_order_relaxed);
    g_err_count.store(0, std::memory_order_relaxed);
    OpenSinksLocked(g_project_dir, kLogPrefix);
}

}  // namespace br::logger

// Implement SDK logx:: interface so all SDK runtime & kernel logs automatically flow into /storage/emulated/0/SilentHill2/
namespace logx {

void Init(const std::string& dir, const std::string& prefix, bool /*append*/) {
    std::lock_guard<std::mutex> lk(g_log_mutex);
    if (g_latest_file) return;  // already initialized by br::logger::Initialize
    OpenSinksLocked(fs::path(dir), prefix.empty() ? kLogPrefix : prefix);
}

const std::string& Path() { return g_latest_path; }

void Write(Level lv, const char* fmt, ...) {
    // Always record INF/WRN/ERR/SYS so testing logs are never blank; verbose toggles DBG
    if (!g_verbose.load(std::memory_order_relaxed) && lv == Level::Debug) return;
    char msg[4096];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    g_log_lines.fetch_add(1, std::memory_order_relaxed);
    if (lv == Level::Warn) g_warn_count.fetch_add(1, std::memory_order_relaxed);
    else if (lv == Level::Error) g_err_count.fetch_add(1, std::memory_order_relaxed);

    // Update lock-free crash breadcrumbs automatically
    if (std::strncmp(msg, "open ", 5) == 0) {
        CopyBreadcrumb(g_last_file_buf, sizeof(g_last_file_buf), msg + 5);
    } else if (std::strncmp(msg, "d3d", 3) == 0 || std::strncmp(msg, "vulkan", 6) == 0 ||
               std::strncmp(msg, "renderer", 8) == 0) {
        CopyBreadcrumb(g_last_gfx_buf, sizeof(g_last_gfx_buf), msg);
    }

    double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_boot_time).count();
    static constexpr const char* kTags[] = {"DBG", "INF", "WRN", "ERR", "SYS"};
    size_t tid = std::hash<std::thread::id>()(std::this_thread::get_id()) & 0xFFFF;

    char line[4300];
    int n = std::snprintf(line, sizeof(line), "[%9.3f] [%s] [t%04zx] %s\n", elapsed, kTags[static_cast<int>(lv)], tid, msg);
    if (n <= 0) return;
    n = std::min(n, static_cast<int>(sizeof(line)) - 1);

    std::lock_guard<std::mutex> lk(g_log_mutex);
    auto now_flush = std::chrono::steady_clock::now();
    bool should_flush = (lv >= Level::Warn || lv == Level::Report ||
                         std::chrono::duration_cast<std::chrono::milliseconds>(now_flush - g_last_flush).count() >= 250);
    if (g_latest_file) {
        std::fwrite(line, 1, static_cast<size_t>(n), g_latest_file);
        if (should_flush) {
            std::fflush(g_latest_file);
            g_last_flush = now_flush;
        }
    }
    if (g_archive_file) {
        std::fwrite(line, 1, static_cast<size_t>(n), g_archive_file);
        if (should_flush) std::fflush(g_archive_file);
    }
#ifdef __ANDROID__
    int prio = ANDROID_LOG_INFO;
    if (lv == Level::Debug) prio = ANDROID_LOG_DEBUG;
    else if (lv == Level::Warn) prio = ANDROID_LOG_WARN;
    else if (lv == Level::Error) prio = ANDROID_LOG_ERROR;
    __android_log_print(prio, "SH2Recomp", "%s", msg);
#else
    std::fwrite(line, 1, static_cast<size_t>(n), stderr);
#endif
}

void Flush() {
    std::lock_guard<std::mutex> lk(g_log_mutex);
    if (g_latest_file) std::fflush(g_latest_file);
    if (g_archive_file) std::fflush(g_archive_file);
}

}  // namespace logx
