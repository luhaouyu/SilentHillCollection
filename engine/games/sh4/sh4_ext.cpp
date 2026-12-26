// Silent Hill 4: The Room (USA, XDK 5849) native extensions:
//  - HLE D3DDevice_DrawIndexedVerticesUP (0x001849A0) -> Vulkan indexed user-pointer draws
//  - HLE stubs for extra XDK 5849 DSound buffer methods (Pause, SetRolloffFactor, SetDopplerFactor)
//  - Free Over-The-Shoulder TPP camera (in Otherworld third-person stages; hands-off in Room 302 FPV & cutscenes)
//    with native SH4 wall-collision pushback (sub_001035E0) + hysteresis anti-jitter smoothing
//  - Custom live vertical FOV slider (works across Classic, Free OTS TPP, and Room 302 FPV)
//  - 60/90 FPS real-time speed unlock (dynamic tick-rate sync on 0x00269778 for sub_00157C40)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include "core/config.h"
#include "core/log.h"
#include "input/pad_hub.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"
#include "x86_recomp_shared.h"

using namespace kernel;

// -----------------------------------------------------------------------------
// 1. D3DDevice_DrawIndexedVerticesUP (0x001849A0) — 5-arg stdcall (ret 0x14)
//    (PrimitiveType, IndexCount, pIndexData, pVertexStreamZeroData, VertexStreamZeroStride)
// -----------------------------------------------------------------------------
X86_FUNC(sub_001849A0) {
    uint32_t sp = ctx.esp;
    uint32_t prim   = R32(sp + 4);
    uint32_t count  = R32(sp + 8);
    uint32_t idx_va = R32(sp + 12);
    uint32_t vtx_va = R32(sp + 16);
    uint32_t stride = R32(sp + 20);
    if (count > 0 && stride > 0 && idx_va && vtx_va &&
        mem::IsCommitted(idx_va) && mem::IsCommitted(vtx_va)) {
        const auto* indices  = static_cast<const uint16_t*>(HostPtr(idx_va));
        const void* vertices = HostPtr(vtx_va);
        d3d::DrawIndexedUp(prim, count, indices, vertices, stride);
    }
    ctx.eax = 0;
    ctx.esp = sp + 4 + 20;
}

// -----------------------------------------------------------------------------
// 2. Extra XDK 5849 DSound buffer methods (avoid guest CMcpxVoiceClient* null derefs)
// -----------------------------------------------------------------------------
namespace dsound {
void PauseBuffer(uint32_t obj, uint32_t pause_flag);
void SetBufferRolloff(uint32_t obj, float rolloff);
}
X86_FUNC(sub_001B1DDF) {
    uint32_t sp = ctx.esp;
    dsound::PauseBuffer(R32(sp + 4), R32(sp + 8));
    ctx.eax = 0;
    ctx.esp = sp + 4 + 8;
}
X86_FUNC(sub_001B28DF) {
    uint32_t sp = ctx.esp;
    uint32_t raw = R32(sp + 8);
    float f = 1.0f;
    std::memcpy(&f, &raw, 4);
    dsound::SetBufferRolloff(R32(sp + 4), f);
    ctx.eax = 0;
    ctx.esp = sp + 4 + 12;
}
X86_FUNC(sub_001B2903) { ctx.eax = 0; ctx.esp += 4 + 12; }  // IDirectSoundBuffer_SetDopplerFactor

// -----------------------------------------------------------------------------
// 3. Silent Hill 4 Free OTS TPP Camera + Custom FOV + 60/90 FPS Real-Time Sync
// -----------------------------------------------------------------------------
X86_EXTERN_FUNC(__imp__sub_00023730);  // Native SH4 Camera::BuildFrustumPlanes(Camera* eax)
X86_EXTERN_FUNC(__imp__sub_000F2600);  // Normal gameplay camera commit
X86_EXTERN_FUNC(__imp__sub_001035E0);  // Native SH4 camera wall-collision pushback(out_push_vec, test_pos)
X86_EXTERN_FUNC(__imp__sub_00157B10);  // End-of-frame swap wrapper

namespace {

// Verified SH4 USA XBE (SHA-1 b1de953b8a85c99a60442ab9c3e0a5e60c8823f9) memory map:
constexpr uint32_t kStageIdAddr      = 0x00F9BED0;  // 1 = Room 302 FPV, 10 = Room 302 Past FPV, else Otherworld TPP
constexpr uint32_t kCamPauseFlagAddr = 0x00F9C04C;  // 0 = active gameplay, 1 = paused/cutscene
constexpr uint32_t kCamWorldMatAddr  = 0x00F9BF34;  // 4x4 row-major float camera world matrix (Right, Up, Fwd, Eye)
constexpr uint32_t kCamFovAddr       = 0x00F9BFB4;  // float vertical FOV in radians
constexpr uint32_t kHenryPosAddr     = 0x00F99960;  // vec4(x, y, z, 1) — World Up is (0, -1, 0), units in mm
constexpr uint32_t kHenryYawAddr     = 0x00F999EC;  // float Henry facing yaw (rad)
constexpr uint32_t kTickRateAddr     = 0x00269778;  // int32 frame rate divisor read by sub_00157C40 (GetFrameDeltaTime)

inline float ReadF32(uint32_t va) {
    uint32_t u = R32(va);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
inline void WriteF32(uint32_t va, float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    W32(va, u);
}

struct Vec3 { float x, y, z; };
inline Vec3 Cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline Vec3 Normalize(Vec3 v) {
    float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (l < 1e-6f) return {0.0f, 0.0f, 1.0f};
    return {v.x / l, v.y / l, v.z / l};
}
inline float WrapAngle(float a) {
    constexpr float kPi = 3.14159265f;
    while (a >  kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

struct Sh4OtsState {
    bool  active = false;
    float yaw = 0.0f;
    float pitch = 0.14f;
    float smooth_dist = 1120.0f;
    float hold_timer = 0.0f;
    float last_px = 0.0f, last_py = 0.0f, last_pz = 0.0f;
    uint32_t last_stage = 0;
    std::chrono::steady_clock::time_point last_tp{};
};
Sh4OtsState g_ots;
uint32_t g_col_scratch = 0;

// Test a single world point against SH4's native camera wall-collision list (sub_001035E0).
// Returns true if the point penetrates a wall and outputs the pushback vector.
bool TestSh4Wall(X86Context& parent_ctx, uint8_t* base, Vec3 pt, Vec3& out_push) {
    if (!g_col_scratch) {
        g_col_scratch = mem::AllocSystem(64);
    }
    if (!g_col_scratch) return false;

    uint32_t push_va = g_col_scratch;
    uint32_t pos_va  = g_col_scratch + 16;
    WriteF32(push_va + 0, 0.0f); WriteF32(push_va + 4, 0.0f);
    WriteF32(push_va + 8, 0.0f); WriteF32(push_va + 12, 0.0f);
    WriteF32(pos_va  + 0, pt.x); WriteF32(pos_va  + 4, pt.y);
    WriteF32(pos_va  + 8, pt.z); WriteF32(pos_va  + 12, 1.0f);

    X86Context c = parent_ctx;
    // cdecl: sub_001035E0(out_push_vec, test_pos)
    c.esp -= 12;
    W32(c.esp + 0, 0xDEADC0DEu);
    W32(c.esp + 4, push_va);
    W32(c.esp + 8, pos_va);
    __imp__sub_001035E0(c, base);
    if (c.eax != 0) {
        out_push = {ReadF32(push_va + 0), ReadF32(push_va + 4), ReadF32(push_va + 8)};
        return true;
    }
    return false;
}

void UpdateSh4TickRate() {
    if (!mem::IsCommitted(kTickRateAddr)) return;
    const auto& cfg = br::config::Current();
    static auto prev = std::chrono::steady_clock::now();
    static float ema_fps = 60.0f;
    auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - prev).count();
    prev = now;
    if (dt > 0.002f && dt < 0.25f) {
        float inst = std::clamp(1.0f / dt, 24.0f, 120.0f);
        ema_fps = ema_fps * 0.88f + inst * 0.12f;
    }
    if (cfg.fps_limit > 60 || cfg.fps_limit == 0) {
        uint32_t target = uint32_t(std::clamp(std::lround(ema_fps), 30L, 120L));
        W32(kTickRateAddr, target);
    } else {
        W32(kTickRateAddr, 60u);
    }
}

}  // namespace

// Widen ONLY SH4's CPU frustum culling planes in widescreen (16:9 / Fill) with generous fast-turn margin
// so side buildings, walls, and Room 302 furniture NEVER pop out or flicker when turning quickly left/right!
// (Projection matrix in sub_000235F0 stays at native 4:3 so Vulkan Hor+ Flatten produces zero distortion.)
X86_FUNC(sub_00023730) {
    uint32_t cam = ctx.eax;
    const auto& cfg = br::config::Current();
    if (cfg.aspect_mode != 0 && cam && mem::IsCommitted(cam + 76u)) {
        float orig_aspect = ReadF32(cam + 72u);
        if (std::isfinite(orig_aspect) && orig_aspect > 0.5f && orig_aspect < 4.0f) {
            float cull_aspect = (cfg.aspect_mode == 2) ? 2.85f : 2.20f;
            if (cull_aspect > orig_aspect) {
                WriteF32(cam + 72u, cull_aspect);
                __imp__sub_00023730(ctx, base);
                WriteF32(cam + 72u, orig_aspect);
                return;
            }
        }
    }
    __imp__sub_00023730(ctx, base);
}

// Sync SH4 frame delta-time rate on every main swap so 60/90 FPS runs at 100% real-time speed
X86_FUNC(sub_00157B10) {
    UpdateSh4TickRate();
    __imp__sub_00157B10(ctx, base);
}

// Normal gameplay camera commit: applies Custom FOV + Free Over-The-Shoulder TPP Camera in Otherworld
X86_FUNC(sub_000F2600) {
    const auto& cfg = br::config::Current();
    const uint32_t stage = mem::IsCommitted(kStageIdAddr) ? R32(kStageIdAddr) : 0;
    const uint32_t paused = mem::IsCommitted(kCamPauseFlagAddr) ? R32(kCamPauseFlagAddr) : 1;

    // 1. Custom vertical FOV (works in Classic, Room 302 FPV, and Free OTS TPP)
    constexpr float kDegToRad = 3.14159265f / 180.0f;
    if (cfg.camera_fov > 0 && mem::IsCommitted(kCamFovAddr)) {
        float fov_deg = std::clamp(float(cfg.camera_fov), 40.0f, 100.0f);
        WriteF32(kCamFovAddr, fov_deg * kDegToRad);
    }

    // 2. Free Over-The-Shoulder TPP Camera temporarily disabled on SH4 (native SH4 camera avoids
    //    Otherworld movement-angle desync and room frustum culling glitches). Keep Room 302 FPV
    //    touch-swipe steering the Xbox Right Stick smoothly!
    const bool allow_ots = false;
    (void)paused;

    if (!allow_ots) {
        g_ots.active = false;
        br::pad::SetSwipeToRightStick(stage == 1 || stage == 10);
        __imp__sub_000F2600(ctx, base);
        return;
    }
    br::pad::SetSwipeToRightStick(false);

    float px = ReadF32(kHenryPosAddr + 0);
    float py = ReadF32(kHenryPosAddr + 4);
    float pz = ReadF32(kHenryPosAddr + 8);
    float hyaw = ReadF32(kHenryYawAddr);

    if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz) ||
        (std::fabs(px) < 1e-3f && std::fabs(py) < 1e-3f && std::fabs(pz) < 1e-3f)) {
        g_ots.active = false;
        __imp__sub_000F2600(ctx, base);
        return;
    }

    auto now = std::chrono::steady_clock::now();
    float dt = g_ots.active ? std::chrono::duration<float>(now - g_ots.last_tp).count() : 0.016f;
    g_ots.last_tp = now;
    dt = std::clamp(dt, 0.001f, 0.06f);

    // Re-initialize behind Henry on first frame or room teleport
    float jump = std::sqrt((px - g_ots.last_px) * (px - g_ots.last_px) +
                           (py - g_ots.last_py) * (py - g_ots.last_py) +
                           (pz - g_ots.last_pz) * (pz - g_ots.last_pz));
    if (!g_ots.active || g_ots.last_stage != stage || jump > 2500.0f) {
        g_ots.active = true;
        g_ots.last_stage = stage;
        g_ots.yaw = std::isfinite(hyaw) ? hyaw : 0.0f;
        g_ots.pitch = 0.14f;
        g_ots.smooth_dist = 1120.0f;
        g_ots.hold_timer = 0.0f;
    }
    g_ots.last_px = px; g_ots.last_py = py; g_ots.last_pz = pz;

    // Consume right-side touch swipe & right stick
    float tdx = 0.0f, tdy = 0.0f, rx = 0.0f, ry = 0.0f;
    bool l2_center = false;
    br::pad::ConsumeCameraInput(tdx, tdy, rx, ry, l2_center);

    constexpr float kTouchYawSens   = 0.0046f;
    constexpr float kTouchPitchSens = 0.0036f;
    constexpr float kStickYawSpeed  = 2.6f;
    constexpr float kStickPitchSpeed = 1.8f;
    g_ots.yaw   = WrapAngle(g_ots.yaw - tdx * kTouchYawSens - rx * kStickYawSpeed * dt);
    g_ots.pitch = std::clamp(g_ots.pitch + tdy * kTouchPitchSens + ry * kStickPitchSpeed * dt, -0.45f, 0.72f);

    if (l2_center && std::isfinite(hyaw)) {
        float diff = WrapAngle(hyaw - g_ots.yaw);
        g_ots.yaw = WrapAngle(g_ots.yaw + diff * std::min(1.0f, dt * 11.0f));
        g_ots.pitch += (0.14f - g_ots.pitch) * std::min(1.0f, dt * 10.0f);
    }

    // SH4 coordinate system: -Y is UP, units in millimeters (~1700 mm Henry height)
    constexpr float kShoulderHeight = 1420.0f;
    constexpr float kBaseDist       = 1120.0f;
    constexpr float kMinDist        = 340.0f;
    constexpr float kRightOffset    = 280.0f;

    float cy = std::cos(g_ots.yaw), sy = std::sin(g_ots.yaw);
    float cp = std::cos(g_ots.pitch), sp = std::sin(g_ots.pitch);

    // Camera forward vector looking in direction (yaw, pitch)
    Vec3 fwd = Normalize({sy * cp, sp, cy * cp});
    Vec3 world_up = {0.0f, -1.0f, 0.0f};
    Vec3 right = Normalize(Cross(world_up, fwd));

    // Shoulder pivot slightly to the right of Henry (note SH4 right = cross((0,-1,0), fwd) points to screen-left in LH,
    // so screen-right is -right)
    Vec3 pivot = {
        px - right.x * kRightOffset,
        py - kShoulderHeight,
        pz - right.z * kRightOffset
    };

    // Wall collision guard using SH4's native sub_001035E0 along the boom (with hysteresis anti-jitter)
    float want_dist = kBaseDist;
    for (int i = 1; i <= 4; ++i) {
        float d = kMinDist + (kBaseDist - kMinDist) * (float(i) / 4.0f);
        Vec3 test_pt = {pivot.x - fwd.x * d, pivot.y - fwd.y * d, pivot.z - fwd.z * d};
        Vec3 push{};
        if (TestSh4Wall(ctx, base, test_pt, push)) {
            want_dist = std::max(kMinDist, d - 220.0f);
            break;
        }
    }

    if (want_dist < g_ots.smooth_dist - 10.0f) {
        g_ots.smooth_dist += (want_dist - g_ots.smooth_dist) * std::min(1.0f, dt * 22.0f);
        g_ots.hold_timer = 0.24f;
    } else if (g_ots.hold_timer > 0.0f) {
        g_ots.hold_timer = std::max(0.0f, g_ots.hold_timer - dt);
    } else {
        g_ots.smooth_dist += (want_dist - g_ots.smooth_dist) * std::min(1.0f, dt * 5.5f);
    }

    Vec3 eye = {
        pivot.x - fwd.x * g_ots.smooth_dist,
        pivot.y - fwd.y * g_ots.smooth_dist,
        pivot.z - fwd.z * g_ots.smooth_dist
    };

    // Re-orthonormalize SH4 camera basis: row0=Right, row1=Up=cross(Fwd,Right), row2=Fwd, row3=Eye
    Vec3 f_dir = Normalize({pivot.x - eye.x, pivot.y - eye.y, pivot.z - eye.z});
    Vec3 r_dir = Normalize(Cross(world_up, f_dir));
    Vec3 u_dir = Normalize(Cross(f_dir, r_dir));

    // Write 4x4 row-major world matrix directly into 0x00F9BF34
    WriteF32(kCamWorldMatAddr + 0x00, r_dir.x); WriteF32(kCamWorldMatAddr + 0x04, r_dir.y);
    WriteF32(kCamWorldMatAddr + 0x08, r_dir.z); WriteF32(kCamWorldMatAddr + 0x0C, 0.0f);

    WriteF32(kCamWorldMatAddr + 0x10, u_dir.x); WriteF32(kCamWorldMatAddr + 0x14, u_dir.y);
    WriteF32(kCamWorldMatAddr + 0x18, u_dir.z); WriteF32(kCamWorldMatAddr + 0x1C, 0.0f);

    WriteF32(kCamWorldMatAddr + 0x20, f_dir.x); WriteF32(kCamWorldMatAddr + 0x24, f_dir.y);
    WriteF32(kCamWorldMatAddr + 0x28, f_dir.z); WriteF32(kCamWorldMatAddr + 0x2C, 0.0f);

    WriteF32(kCamWorldMatAddr + 0x30, eye.x);   WriteF32(kCamWorldMatAddr + 0x34, eye.y);
    WriteF32(kCamWorldMatAddr + 0x38, eye.z);   WriteF32(kCamWorldMatAddr + 0x3C, 1.0f);

    // Comfortable default OTS FOV (50 deg vFOV) unless user picked custom FOV
    if (cfg.camera_fov == 0 && mem::IsCommitted(kCamFovAddr)) {
        WriteF32(kCamFovAddr, 50.0f * kDegToRad);
    }

    __imp__sub_000F2600(ctx, base);
}
