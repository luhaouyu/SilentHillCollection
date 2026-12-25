// ARM64 Linux headless boot verifier for Silent Hill 2: Restless Dreams (XDK 3925/3936)
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <execinfo.h>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include "app/app.h"
#include "core/config.h"
#include "core/log.h"
#include "core/logger.h"
#include "image_symbols.h"
#include "input/pad_hub.h"
#include "kernel/disc.h"
#include "kernel/kernel.h"

namespace br::pad {
bool IsOverlayActive() { return false; }
void ConsumeCameraInput(float& dx, float& dy, float& rx, float& ry, bool& l2) {
    dx = dy = rx = ry = 0.0f;
    l2 = false;
}
}

namespace {
void CrashHandler(int sig, siginfo_t* info, void*) {
    uintptr_t addr = info ? reinterpret_cast<uintptr_t>(info->si_addr) : 0;
    uintptr_t base = reinterpret_cast<uintptr_t>(kernel::g_base);
    int64_t gva = base ? static_cast<int64_t>(addr) - static_cast<int64_t>(base) : -1;
    char buf[256];
    int n = std::snprintf(buf, sizeof(buf),
                          "\n[CRASH] sig=%d si_addr=%p guest_va=0x%08llX (base=%p)\n",
                          sig, info ? info->si_addr : nullptr,
                          (unsigned long long)(gva >= 0 ? gva : 0),
                          reinterpret_cast<void*>(base));
    if (n > 0) (void)write(STDERR_FILENO, buf, size_t(n));
    void* bt[16];
    int frames = backtrace(bt, 16);
    backtrace_symbols_fd(bt, frames, STDERR_FILENO);
    _exit(128 + sig);
}
}  // namespace

int main(int argc, char** argv) {
    struct sigaction sa {};
    sa.sa_sigaction = CrashHandler;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, nullptr);
    sigaction(SIGBUS, &sa, nullptr);
    std::string iso_path = argc > 1 ? argv[1] : "/storage/emulated/0/SilentHill2/Silent Hill 2 - Restless Dreams.iso";
    int run_secs = argc > 2 ? std::atoi(argv[2]) : 6;
    std::filesystem::path proj_dir = std::filesystem::path(iso_path).parent_path();

    br::logger::Initialize(proj_dir);
    br::logger::SetVerbose(true);
    br::config::SetConfigDir(proj_dir / "config");
    br::config::Load();

    LOGI("headless: mounting ISO %s", iso_path.c_str());
    auto disc = std::make_unique<kernel::Disc>();
    std::string err;
    if (!disc->Open(iso_path, err)) {
        LOGE("headless: failed to open ISO: %s", err.c_str());
        return 1;
    }
    std::vector<uint8_t> xbe;
    if (!disc->Load(IMAGE_XBE, xbe)) {
        LOGE("headless: failed to read %s from ISO", IMAGE_XBE);
        return 1;
    }
    LOGI("headless: loaded %s (%zu bytes) from ISO", IMAGE_XBE, xbe.size());
    kernel::MountDisc(std::move(disc));

    if (app::kGame.init) app::kGame.init();
    std::filesystem::path hdd = proj_dir / "hdd";
    std::error_code ec;
    std::filesystem::create_directories(hdd, ec);

    if (!kernel::Boot(std::move(xbe), IMAGE_XBE, proj_dir.string(), hdd.string())) {
        LOGE("headless: kernel::Boot failed");
        return 1;
    }

    for (int i = 0; i < run_secs; ++i) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        logx::Flush();
    }
    LOGI("headless: survived %d seconds cleanly!", run_secs);
    logx::Flush();
    std::_Exit(0);
}
