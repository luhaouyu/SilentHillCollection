// Unified JNI bridge connecting com.shcollection.port.NativeEngine <-> engine/* (isolated per-game process)
#ifdef __ANDROID__
#include <jni.h>
#include <SDL3/SDL.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>

#include "core/cheats.h"
#include "core/config.h"
#include "core/log.h"
#include "core/logger.h"
#include "core/storage.h"
#include "input/pad_hub.h"

namespace br::jni {

#ifdef __ANDROID__
namespace {
JavaVM* g_vm = nullptr;
jclass g_bridge_cls = nullptr;
jmethodID g_mid_menu_nav = nullptr;
jmethodID g_mid_rumble = nullptr;
std::mutex g_jni_mutex;

JNIEnv* GetEnv(bool& detach) {
    detach = false;
    if (!g_vm) return nullptr;
    JNIEnv* env = nullptr;
    if (g_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_EDETACHED) {
        if (g_vm->AttachCurrentThread(&env, nullptr) == JNI_OK) detach = true;
        else return nullptr;
    }
    return env;
}
}  // namespace

void NotifyMenuNav(int action) {
    std::lock_guard<std::mutex> lk(g_jni_mutex);
    if (!g_bridge_cls || !g_mid_menu_nav) return;
    bool detach = false;
    if (JNIEnv* env = GetEnv(detach)) {
        env->CallStaticVoidMethod(g_bridge_cls, g_mid_menu_nav, jint(action));
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (detach) g_vm->DetachCurrentThread();
    }
}

void NotifyRumble(int left, int right) {
    std::lock_guard<std::mutex> lk(g_jni_mutex);
    if (!g_bridge_cls || !g_mid_rumble) return;
    bool detach = false;
    if (JNIEnv* env = GetEnv(detach)) {
        env->CallStaticVoidMethod(g_bridge_cls, g_mid_rumble, jint(left), jint(right));
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (detach) g_vm->DetachCurrentThread();
    }
}

static std::string FromJString(JNIEnv* env, jstring js) {
    if (!js) return {};
    const char* c = env->GetStringUTFChars(js, nullptr);
    std::string s = c ? c : "";
    if (c) env->ReleaseStringUTFChars(js, c);
    return s;
}

extern "C" {

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    g_vm = vm;
    br::logger::InstallCrashHandlers();
    br::logger::SetStage("jni_onload");
    return JNI_VERSION_1_6;
}

JNIEXPORT void JNICALL Java_com_shcollection_port_NativeEngine_nativeInitBridge(
    JNIEnv* env, jclass cls, jstring jProjectDir, jstring jInternalDir, jstring jCustomIso) {
    {
        std::lock_guard<std::mutex> lk(g_jni_mutex);
        if (!g_bridge_cls) {
            g_bridge_cls = reinterpret_cast<jclass>(env->NewGlobalRef(cls));
            g_mid_menu_nav = env->GetStaticMethodID(g_bridge_cls, "onNativeMenuNav", "(I)V");
            g_mid_rumble = env->GetStaticMethodID(g_bridge_cls, "onNativeRumble", "(II)V");
        }
    }
    std::string proj = FromJString(env, jProjectDir);
    std::string intern = FromJString(env, jInternalDir);
    std::string iso = FromJString(env, jCustomIso);

    br::storage::Configure(proj, intern, iso);
    br::logger::Initialize(br::storage::Paths().project_dir);
    br::logger::InstallCrashHandlers();
    br::logger::SetStage("jni_init");
    br::config::SetConfigDir(br::storage::Paths().config_dir);
    br::config::Load();
    br::logger::SetVerbose(br::config::Current().verbose_log);
    br::cheats::Configure(br::config::Current().unlimited_health, br::config::Current().unlimited_mana);
    LOGI("jni: bridge initialized | project=%s | internal=%s | iso=%s | verbose=%d",
         proj.c_str(), intern.c_str(), iso.c_str(), int(br::config::Current().verbose_log));
}

JNIEXPORT void JNICALL Java_com_shcollection_port_NativeEngine_nativeSetIsoPath(
    JNIEnv* env, jclass, jstring jIsoPath) {
    std::string iso = FromJString(env, jIsoPath);
    br::storage::SetCustomIso(iso);
    LOGI("jni: ISO path updated at runtime: %s", iso.c_str());
}

JNIEXPORT void JNICALL Java_com_shcollection_port_NativeEngine_nativeSetTouchPad(
    JNIEnv*, jclass, jint buttons, jint analogMask, jint lx, jint ly, jint rx, jint ry) {
    br::pad::SetTouchState(uint32_t(buttons), uint32_t(analogMask),
                           int16_t(lx), int16_t(ly), int16_t(rx), int16_t(ry));
}

JNIEXPORT void JNICALL Java_com_shcollection_port_NativeEngine_nativeSetOverlayOpen(
    JNIEnv*, jclass, jboolean open) {
    br::pad::SetOverlayActive(open == JNI_TRUE);
    if (open == JNI_TRUE) br::pad::ClearTouchState();
}

JNIEXPORT void JNICALL Java_com_shcollection_port_NativeEngine_nativeAddCameraDelta(
    JNIEnv*, jclass, jfloat dx, jfloat dy) {
    br::pad::AddTouchLookDelta(float(dx), float(dy));
}

JNIEXPORT void JNICALL Java_com_shcollection_port_NativeEngine_nativeApplyConfig(
    JNIEnv*, jclass,
    jint renderScale, jint aspectMode, jint fpsLimit, jboolean vsync, jboolean frameSkip,
    jint anisotropy, jint postFilter, jboolean fxaa, jint cameraMode, jint cameraFov,
    jint masterVolume, jboolean muted, jint audioLatency,
    jboolean hapticTouch, jboolean gamepadRumble, jint consoleLang,
    jboolean showFpsHud, jboolean verboseLog,
    jboolean unlimitedHealth, jboolean unlimitedMana) {
    auto& c = br::config::Current();
    c.render_scale = uint32_t(renderScale);
    c.aspect_mode = uint32_t(aspectMode);
    c.fps_limit = uint32_t(fpsLimit);
    c.vsync = (vsync == JNI_TRUE);
    c.frame_skip = (frameSkip == JNI_TRUE);
    c.anisotropy = uint32_t(anisotropy);
    c.post_filter = uint32_t(postFilter);
    c.fxaa = (fxaa == JNI_TRUE);
    c.camera_mode = uint32_t(cameraMode);
    c.camera_fov = (cameraFov <= 0) ? 0u : uint32_t(std::clamp(int(cameraFov), 40, 100));
    c.master_volume = uint32_t(masterVolume);
    c.muted = (muted == JNI_TRUE);
    c.audio_latency = uint32_t(audioLatency);
    c.haptic_touch = (hapticTouch == JNI_TRUE);
    c.gamepad_rumble = (gamepadRumble == JNI_TRUE);
    c.console_language = uint32_t(consoleLang);
    c.show_fps_hud = (showFpsHud == JNI_TRUE);
    c.verbose_log = (verboseLog == JNI_TRUE);
    c.unlimited_health = (unlimitedHealth == JNI_TRUE);
    c.unlimited_mana = (unlimitedMana == JNI_TRUE);

    br::logger::SetVerbose(c.verbose_log);
    br::cheats::Configure(c.unlimited_health, c.unlimited_mana);
    br::config::Save();
    LOGI("jni: settings updated (scale=%u%%, aspect=%u, fps=%u, cam=%u, fov=%u, vol=%u%%, inf_hp=%d, inf_mana=%d)",
         c.render_scale, c.aspect_mode, c.fps_limit, c.camera_mode, c.camera_fov, c.master_volume,
         int(c.unlimited_health), int(c.unlimited_mana));
}

JNIEXPORT jfloatArray JNICALL Java_com_shcollection_port_NativeEngine_nativeGetTelemetry(JNIEnv* env, jclass) {
    jfloatArray arr = env->NewFloatArray(4);
    if (!arr) return nullptr;
    const auto& tel = br::config::Telemetry();
    jfloat vals[4] = {
        tel.fps.load(std::memory_order_relaxed),
        tel.frame_ms.load(std::memory_order_relaxed),
        static_cast<jfloat>(tel.frames_presented.load(std::memory_order_relaxed)),
        tel.sim_fps.load(std::memory_order_relaxed),
    };
    env->SetFloatArrayRegion(arr, 0, 4, vals);
    return arr;
}

JNIEXPORT jstring JNICALL Java_com_shcollection_port_NativeEngine_nativeGetLogPath(JNIEnv* env, jclass) {
    return env->NewStringUTF(br::logger::ActiveLogPath().c_str());
}

JNIEXPORT jstring JNICALL Java_com_shcollection_port_NativeEngine_nativeReadLogTail(JNIEnv* env, jclass, jint maxLines) {
    std::string tail = br::logger::ReadTail(std::max(1, int(maxLines)));
    return env->NewStringUTF(tail.c_str());
}

JNIEXPORT jstring JNICALL Java_com_shcollection_port_NativeEngine_nativeReadFilteredLog(
    JNIEnv* env, jclass, jint maxLines, jstring jFilter) {
    std::string filter = FromJString(env, jFilter);
    std::string tail = br::logger::ReadFilteredTail(std::max(1, int(maxLines)), filter.empty() ? "ALL" : filter);
    return env->NewStringUTF(tail.c_str());
}

JNIEXPORT jstring JNICALL Java_com_shcollection_port_NativeEngine_nativeExportDiagnosticLog(JNIEnv* env, jclass) {
    std::string exported = br::logger::ExportDiagnosticSnapshot();
    if (!exported.empty()) {
        LOGI("jni: exported diagnostic snapshot to %s", exported.c_str());
    }
    return env->NewStringUTF(exported.c_str());
}

JNIEXPORT void JNICALL Java_com_shcollection_port_NativeEngine_nativeClearLogs(JNIEnv*, jclass) {
    br::logger::ClearLogs();
    LOGI("jni: logs cleared by user");
}

}  // extern "C"
#else
void NotifyMenuNav(int) {}
void NotifyRumble(int, int) {}
#endif

}  // namespace br::jni
