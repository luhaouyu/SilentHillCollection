// SDL3 entry point for Silent Hill 2: Restless Dreams Android Port (libsh2recomp.so)
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "app/app.h"
#include "core/cheats.h"
#include "core/config.h"
#include "core/input.h"
#include "core/log.h"
#include "core/logger.h"
#include "core/runtime_host.h"
#include "core/storage.h"
#include "image_symbols.h"
#include "input/pad_hub.h"
#include "kernel/kernel.h"
#include "video/shader_compiler.h"

namespace {
std::atomic<bool> g_running{true};

#ifdef SHC_PGO_GENERATE
extern "C" int __llvm_profile_write_file(void) __attribute__((weak));
inline void FlushPgoProfile() {
    std::error_code ec;
    std::filesystem::create_directories("/storage/emulated/0/SilentHillCollection/pgo", ec);
    if (__llvm_profile_write_file) {
        const int rc = __llvm_profile_write_file();
        LOGI("pgo: flushed profile (rc=%d)", rc);
    }
}
#else
inline void FlushPgoProfile() {}
#endif
}

int SDL_main(int /*argc*/, char** /*argv*/) {
    // Fallback storage init if JNI wasn't called yet
    if (br::storage::Paths().project_dir.empty()) {
        br::storage::Configure("", "", "");
        br::logger::Initialize(br::storage::Paths().project_dir);
        br::config::SetConfigDir(br::storage::Paths().config_dir);
        br::config::Load();
    }
    br::logger::InstallCrashHandlers();
    br::logger::SetStage("sdl_init");

    LOGI("=========================================================");
    LOGI("%s Android Port — Engine Booting", br::storage::kGameTitle);
    LOGI("Log file: %s | Crash log: %s",
         br::logger::ActiveLogPath().c_str(), br::logger::CrashLogPath().c_str());
    LOGI("=========================================================");

    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD | SDL_INIT_HAPTIC)) {
        LOGE("entry: SDL_Init failed: %s", SDL_GetError());
        return 1;
    }

    SDL_Window* win = SDL_CreateWindow(br::storage::kGameTitle, 1280, 720,
                                       SDL_WINDOW_VULKAN | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_RESIZABLE);
    if (!win) {
        LOGE("entry: SDL_CreateWindow failed: %s", SDL_GetError());
        return 1;
    }
    br::host::SetWindow(win);
    br::logger::SetStage("shader_init");
    br::shader::Init(br::storage::Paths().shader_cache);
    input::Init();
    app::LogSystem();
    br::logger::SetStage("mount_xbe");

    std::vector<uint8_t> xbe;
    std::string err;
    if (!br::storage::MountAndLoadXbe(xbe, err)) {
        LOGE("entry: cannot start game yet: %s", err.c_str());
#ifdef __ANDROID__
        bool warned = false;
        while (g_running.load(std::memory_order_relaxed)) {
            SDL_Event wait_ev;
            while (SDL_PollEvent(&wait_ev)) {
                if (wait_ev.type == SDL_EVENT_QUIT || wait_ev.type == SDL_EVENT_TERMINATING) {
                    g_running.store(false);
                }
            }
            if (!g_running.load(std::memory_order_relaxed)) break;
            if (br::storage::MountAndLoadXbe(xbe, err)) break;
            if (!warned) {
                LOGW("entry: waiting for %s ISO in %s",
                     br::storage::kGameTitle,
                     br::storage::Paths().project_dir.string().c_str());
                warned = true;
            }
            SDL_Delay(500);
        }
        if (!g_running.load(std::memory_order_relaxed)) {
            SDL_DestroyWindow(win);
            SDL_Quit();
            return 1;
        }
#else
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Silent Hill 2: Restless Dreams", err.c_str(), win);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
#endif
    }

    if (app::kGame.init) app::kGame.init();

    // Boot Xbox guest kernel on its own thread while main thread pumps SDL3 lifecycle/events
    std::thread guest_thread([xbe = std::move(xbe)]() mutable {
        const auto& paths = br::storage::Paths();
        br::logger::SetStage("guest_boot");
        LOGI("entry: booting %s XBE (size=%zu bytes, hdd=%s)",
             br::storage::kGameTitle, xbe.size(), paths.hdd_dir.string().c_str());
        // Route Xbox X:/Y:/Z: scratch cache partitions to fast native internal storage instead of Android's
        // slow FUSE /storage/emulated/0/, while keeping E: saves on external storage.
        kernel::SetScratchDir((paths.internal_dir / (std::string("xbox_cache_") + br::storage::kGameId)).string());
#ifdef SH_GAME_SH3_PC
        const char* guest_exe_name = "sh3.exe";
#else
        const char* guest_exe_name = "default.xbe";
#endif
        if (!kernel::Boot(std::move(xbe), guest_exe_name, paths.project_dir.string(), paths.hdd_dir.string())) {
            LOGE("entry: kernel::Boot returned false!");
            g_running.store(false);
        }
    });
    guest_thread.detach();

    SDL_Event ev;
    while (g_running.load(std::memory_order_relaxed)) {
        br::cheats::Tick();
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
                case SDL_EVENT_QUIT:
                case SDL_EVENT_TERMINATING:
                    g_running.store(false);
                    break;
                case SDL_EVENT_WILL_ENTER_BACKGROUND:
                case SDL_EVENT_DID_ENTER_BACKGROUND:
                    LOGI("entry: lifecycle -> background");
                    FlushPgoProfile();
                    br::host::SetForeground(false);
                    br::logger::SetForeground(false);
                    logx::Flush();
                    break;
                case SDL_EVENT_WILL_ENTER_FOREGROUND:
                case SDL_EVENT_DID_ENTER_FOREGROUND:
                    LOGI("entry: lifecycle -> foreground");
                    br::host::SetForeground(true);
                    br::logger::SetForeground(true);
                    br::host::BumpSurfaceEpoch();
                    break;
                case SDL_EVENT_WINDOW_RESIZED:
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                    LOGI("entry: window resized (%dx%d)", ev.window.data1, ev.window.data2);
                    br::host::BumpSurfaceEpoch();
                    break;
                default:
                    br::pad::HandleSdlEvent(&ev);
                    break;
            }
        }
        SDL_Delay(4);
    }

    LOGI("entry: shutting down cleanly");
    FlushPgoProfile();
    logx::Flush();
    SDL_DestroyWindow(win);
    SDL_Quit();
    std::_Exit(0);
}
