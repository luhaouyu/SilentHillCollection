// XDK 3925 D3D8 & Silent Hill 2 runtime extensions:
//  - D3D_InternalAddRef / D3DResource_AddRef / D3DResource_Release (non-recursive safe guards)
//  - D3DDevice_MakeSpace1 (1-arg stdcall), D3DDevice_Present, D3DDevice_GetDisplayFieldStatus
//  - D3DDevice_GetBackBuffer / GetRenderTarget / GetDepthStencilSurface (out-param XDK 3925 ABI)
//  - D3DDevice_SetVertexShaderConstant (3-arg stdcall with +96 constant offset)
//  - Multi-core safe Criware ADX/Sofdec lock (ADXM_Lock / Unlock / UnlockAll / RelockAll)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>

#include "core/config.h"
#include "core/log.h"
#include "core/logger.h"
#include "gpu/state.h"
#include "input/pad_hub.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"

using namespace kernel;

#if defined(HAS_D3D_InternalAddRef) && HAS_D3D_InternalAddRef
HLE_STDCALL(D3D_InternalAddRef, 1) {
    uint32_t res = a[0];
    if (!res || !mem::IsCommitted(res)) return 0;
    uint32_t common = R32(res);
    if (!(common & 0x780000u) && (common & 0x70000u) == 0x50000u) {
        uint32_t parent = R32(res + 0x14);
        if (parent && parent != res && mem::IsCommitted(parent)) {
            W32(parent, R32(parent) + 0x80000u);
        }
    }
    W32(res, common + 0x80000u);
    return 0;
}
#endif

#if defined(HAS_D3DResource_AddRef) && HAS_D3DResource_AddRef
HLE_STDCALL(D3DResource_AddRef, 1) {
    uint32_t res = a[0];
    if (!res || !mem::IsCommitted(res)) return 0;
    uint32_t common = R32(res);
    uint32_t ext = common & 0xFFFFu;
    if (ext == 0u && (common & 0x70000u) == 0x50000u) {
        uint32_t parent = R32(res + 0x14);
        if (parent && parent != res && mem::IsCommitted(parent)) {
            W32(parent, R32(parent) + 1u);
        }
    }
    W32(res, common + 1u);
    return ext + 1u;
}
#endif

namespace {
// Destroy a guest-allocated D3DResource via XDK 3925's D3D_DestroyResource (0x001D0CA0), which blocks on
// GPU, frees private data, calls MmFreeContiguousMemory on its pixel/vertex buffer, and LocalFree(res).
// Host-created backbuffer/depth surfaces live in AllocSystem (>= 0x80000000) and are never freed here.
inline void DestroyGuestResource(X86Context& ctx, uint32_t res) {
    if (!res || res >= 0x80000000u || !mem::IsCommitted(res)) return;
    CallGuest(ctx, 0x001D0CA0u, {res});
}
}  // namespace

#if defined(HAS_D3D_InternalRelease) && HAS_D3D_InternalRelease
HLE_STDCALL(D3D_InternalRelease, 1) {
    uint32_t res = a[0];
    if (!res || !mem::IsCommitted(res)) return 0;
    uint32_t common = R32(res);
    uint32_t iref = common & 0x780000u;
    if (iref == 0u) return 0;
    if (iref == 0x80000u) {
        if ((common & 0x70000u) == 0x50000u) {
            uint32_t parent = R32(res + 0x14);
            if (parent && parent != res && mem::IsCommitted(parent)) {
                uint32_t pc = R32(parent);
                if (pc & 0x780000u) {
                    pc -= 0x80000u;
                    W32(parent, pc);
                    if ((pc & 0x78FFFFu) == 0u) DestroyGuestResource(ctx, parent);
                }
            }
        }
        common = R32(res);
        if ((common & 0xFFFFu) == 0u) {
            DestroyGuestResource(ctx, res);
            return 0;
        }
    }
    W32(res, common - 0x80000u);
    return 0;
}
#endif

#if defined(HAS_D3DResource_Release) && HAS_D3DResource_Release
HLE_STDCALL(D3DResource_Release, 1) {
    uint32_t res = a[0];
    if (!res || !mem::IsCommitted(res)) return 0;
    uint32_t common = R32(res);
    uint32_t ext = common & 0xFFFFu;
    if (ext == 0u) return 0;
    if (ext == 1u) {
        if ((common & 0x70000u) == 0x50000u) {
            uint32_t parent = R32(res + 0x14);
            if (parent && parent != res && mem::IsCommitted(parent)) {
                CallGuest(ctx, 0x001D0E00u, {parent});
            }
        }
        common = R32(res);
        if ((common & 0x780000u) == 0u) {
            DestroyGuestResource(ctx, res);
            return 0;
        }
    }
    W32(res, common - 1u);
    return (common - 1u) & 0xFFFFu;
}
#endif

#if defined(HAS_D3DDevice_MakeSpace1) && HAS_D3DDevice_MakeSpace1
HLE_STDCALL(D3DDevice_MakeSpace1, 1) {
    return d3d::ScratchPushBuffer();
}
#endif

#if defined(HAS_D3DDevice_Present) && HAS_D3DDevice_Present
namespace {
uint8_t g_sh2_game_vblank_div = 2;
uint32_t g_sh2_present_counter = 0;
uint32_t g_sh2_last_cam_commit_present = 0;
std::chrono::steady_clock::time_point g_sh2_last_voice_tp{};
bool g_sh2_had_voice = false;

// Detect active SH2 in-engine cutscene OR voiced dialogue:
//  - 0x00E76F94: GetCutsceneID() (sub_000D9F50) — non-zero for the ENTIRE duration of every in-engine
//    cutscene (including silent intros before dialogue begins, so frame-counted subtitles never run 2x!).
//  - 0x00D7EAC0: demo voice stream active (sub_0012C560).
//  - 0x00D7EAC4: voice.afs single-line dialogue active (sub_0012C610).
//  - 0x006AF580..0x006AF58C: Criware ADXT handles (ADXT_GetStat byte[+1] in 1..4).
inline bool Sh2CutsceneOrVoiceActive() {
    if (mem::IsCommitted(0x00E76F94u) && R32(0x00E76F94u) != 0u) return true;
    if (mem::IsCommitted(0x00D7EAC0u) && R32(0x00D7EAC0u) != 0u) return true;
    if (mem::IsCommitted(0x00D7EAC4u) && R32(0x00D7EAC4u) != 0u) return true;
    bool playing = false;
    if (mem::IsCommitted(0x006AF580u)) {
        uint32_t adxt = R32(0x006AF580u);
        if (adxt && mem::IsCommitted(adxt + 2u)) {
            int8_t stat = static_cast<int8_t>(G<uint8_t>(adxt + 1u));
            playing = (stat >= 1 && stat <= 4);
        }
    }
    auto now = std::chrono::steady_clock::now();
    if (playing) {
        g_sh2_last_voice_tp = now;
        g_sh2_had_voice = true;
        return true;
    }
    if (g_sh2_had_voice) {
        float elapsed = std::chrono::duration<float>(now - g_sh2_last_voice_tp).count();
        if (elapsed < 1.0f) return true;
        g_sh2_had_voice = false;
    }
    return false;
}

inline bool Sh2InFreeGameplay() {
    if (Sh2CutsceneOrVoiceActive()) return false;
    // Require SH2_CamCommit (0x001371A0) to have run recently so cutscenes/FMVs/inspects never unlock 60 FPS!
    if ((g_sh2_present_counter - g_sh2_last_cam_commit_present) > 2u) return false;
    return mem::IsCommitted(0x00FF7F90u) &&
           mem::IsCommitted(0x00FED880u) &&
           R32(0x00FF7F90u) == 0u &&
           (R32(0x00FED7C8u) & 3u) == 0u &&
           R32(0x00FED7C0u) != 0u;
}
inline uint8_t EffectiveSh2VBlankDiv() {
    // Always lock cutscenes & voiced dialogues to exact native 30 FPS (divider 2) from frame 1
    // so SH2's frame-counted subtitle timer stays 100% synced with animations & spoken audio!
    if (Sh2CutsceneOrVoiceActive()) return 2u;
    uint32_t cap = br::config::Current().fps_limit;
    if (cap == 0 || cap > 30) {
        // Unlock 30 -> 60/90 FPS ONLY during active silent free gameplay!
        if (Sh2InFreeGameplay()) return 1u;
        return g_sh2_game_vblank_div >= 1u ? g_sh2_game_vblank_div : 2u;
    }
    return g_sh2_game_vblank_div >= 2u ? g_sh2_game_vblank_div : 2u;
}
inline void SyncSh2VBlankDiv() {
    static uint8_t s_last_div = 0;
    if (mem::IsCommitted(0x00DF567Fu)) {
        auto* p = static_cast<uint8_t*>(HostPtr(0x00DF567Fu));
        uint8_t want = EffectiveSh2VBlankDiv();
        if (*p != want) *p = want;
        if (want != s_last_div) {
            s_last_div = want;
            uint32_t cid = mem::IsCommitted(0x00E76F94u) ? R32(0x00E76F94u) : 0u;
            uint32_t dv = mem::IsCommitted(0x00D7EAC0u) ? R32(0x00D7EAC0u) : 0u;
            uint32_t va = mem::IsCommitted(0x00D7EAC4u) ? R32(0x00D7EAC4u) : 0u;
            LOGI("sh2: vblank_div=%u (cutscene_id=%u demo_voice=%u voice_afs=%u)", want, cid, dv, va);
        }
    }
    // Sync SH2's native display refresh-rate divisor (0x0067A930, used by sub_0011BCA0: dt = vblanks / [0x67A930])
    // so 90 FPS / 120 FPS Unlimited runs at exact 100% real-time speed without fast-forward, while keeping
    // 60.0 Hz base during 30 FPS cutscenes so dialogue subtitles stay frame-accurate!
    if (mem::IsCommitted(0x0067A930u)) {
        uint32_t cap = br::config::Current().fps_limit;
        bool high_hz = (cap == 0u || cap > 60u) && Sh2InFreeGameplay();
        float want_hz = !high_hz ? 60.0f : (cap == 0u ? 120.0f : float(std::clamp(cap, 60u, 120u)));
        float cur_hz = 0.0f;
        uint32_t raw = R32(0x0067A930u);
        std::memcpy(&cur_hz, &raw, 4);
        if (cur_hz > 20.0f && cur_hz < 240.0f && std::fabs(cur_hz - want_hz) > 0.1f) {
            uint32_t wraw = 0;
            std::memcpy(&wraw, &want_hz, 4);
            W32(0x0067A930u, wraw);
        }
    }
}
}  // namespace

HLE_STDCALL(D3DDevice_Present, 4) {
    static uint32_t s_presents = 0;
    ++s_presents;
    g_sh2_present_counter = s_presents;
    SyncSh2VBlankDiv();
    br::logger::NotePresent(s_presents);
    if (s_presents == 1) br::logger::SetStage("rendering");
    if (s_presents <= 3 || s_presents == 10 || s_presents == 30 ||
        s_presents == 60 || s_presents == 120 || s_presents == 180 || (s_presents % 300) == 0) {
        const auto& tel = br::config::Telemetry();
        auto ms = mem::Query();
        LOGI("d3d3925: Present #%u | fps=%.1f sim=%.1f frame=%.2fms | contig=%uKB",
             s_presents, tel.fps.load(std::memory_order_relaxed),
             tel.sim_fps.load(std::memory_order_relaxed),
             tel.frame_ms.load(std::memory_order_relaxed),
             ms.contiguous_used * 4u);
    }
    d3d::SwapFrame(0);
    return 0;
}
#endif

#if defined(HAS_D3DDevice_GetDisplayFieldStatus) && HAS_D3DDevice_GetDisplayFieldStatus
HLE_STDCALL(D3DDevice_GetDisplayFieldStatus, 1) {
    if (a[0]) {
        uint32_t dev = R32(SYM(D3D_pDevice));
        uint32_t vb = dev ? R32(dev + XDK_CDevice_VBlankCount) : 0;
        W32(a[0], 1);       // D3DFIELD_ODD / PROGRESSIVE
        W32(a[0] + 4, vb);  // VBlankCount
    }
    return 0;
}
#endif

#if defined(HAS_D3DDevice_GetBackBuffer) && HAS_D3DDevice_GetBackBuffer
HLE_STDCALL(D3DDevice_GetBackBuffer, 3) {
    uint32_t s = d3d::GetBackBufferSurface(int32_t(a[0]));
    if (a[2]) W32(a[2], s);
    return 0;
}
#endif

#if defined(HAS_D3DDevice_GetRenderTarget) && HAS_D3DDevice_GetRenderTarget
HLE_STDCALL(D3DDevice_GetRenderTarget, 1) {
    uint32_t dev = R32(SYM(D3D_pDevice));
    uint32_t s = dev ? R32(dev + XDK_CDevice_RenderTarget) : 0;
    if (s) W32(s, R32(s) + 1);
    if (a[0]) W32(a[0], s);
    return 0;
}
#endif

#if defined(HAS_D3DDevice_GetDepthStencilSurface) && HAS_D3DDevice_GetDepthStencilSurface
HLE_STDCALL(D3DDevice_GetDepthStencilSurface, 1) {
    uint32_t dev = R32(SYM(D3D_pDevice));
    uint32_t s = dev ? R32(dev + XDK_CDevice_Depth) : 0;
    if (s) W32(s, R32(s) + 1);
    if (a[0]) W32(a[0], s);
    return 0;
}
#endif

#if defined(HAS_D3DDevice_SetVertexShaderConstant) && HAS_D3DDevice_SetVertexShaderConstant
HLE_STDCALL(D3DDevice_SetVertexShaderConstant, 3) {
    std::lock_guard<std::recursive_mutex> lock(d3d::Lock());
    // XDK 3925 shifts constant register index by +96 (0x60) into NV2A 192-constant file
    uint32_t reg = static_cast<uint32_t>(int32_t(a[0]) + 96);
    uint32_t src = a[1];
    uint32_t count = a[2];
    if (src) {
        auto& vsc = d3d::State().vsc;
        for (uint32_t i = 0; i < count && reg + i < 192; ++i) {
            std::memcpy(vsc[reg + i].data(), HostPtr(src + i * 16), 16);
        }
    }
    return 0;
}
#endif

// XDK 3925 NV2A Hardware Visibility Test (occlusion query) HLE.
// SH2 calls BeginVisibilityTest (0x001C9080) -> DrawVerticesUP -> EndVisibilityTest (0x001C90B0)
// -> spin-wait loop on GetVisibilityTestResult (0x001C77F0) inside sub_00108300 (indoor light/flashlight
// lens-flare glare test, triggered on entering Wood Side Apartments ap33).
// Without HLE, EndVisibilityTest leaves the NV2A DMA report sentinel at 0xFFFFFFFF forever and
// GetVisibilityTestResult returns D3DERR_TESTINCOMPLETE (0x88760828) forever, freezing the main thread!
#if defined(HAS_D3DDevice_BeginVisibilityTest) && HAS_D3DDevice_BeginVisibilityTest
HLE_STDCALL(D3DDevice_BeginVisibilityTest, 0) {
    return 0;  // D3D_OK
}
#endif

#if defined(HAS_D3DDevice_EndVisibilityTest) && HAS_D3DDevice_EndVisibilityTest
HLE_STDCALL(D3DDevice_EndVisibilityTest, 1) {
    return 0;  // D3D_OK (do not allocate NV2A report memory or emit raw 0x817CC pushbuffer method)
}
#endif

#if defined(HAS_D3DDevice_GetVisibilityTestResult) && HAS_D3DDevice_GetVisibilityTestResult
// HRESULT D3DDevice_GetVisibilityTestResult(DWORD Index, DWORD* pResult, ULONGLONG* pTimeStamp)
HLE_STDCALL(D3DDevice_GetVisibilityTestResult, 3) {
    if (a[1] && mem::IsCommitted(a[1])) {
        W32(a[1], 0u);  // 0 passing pixels (no glare bleed through walls, zero GPU pipeline stall)
    }
    if (a[2] && mem::IsCommitted(a[2])) {
        W32(a[2], 0u);
        W32(a[2] + 4u, 0u);
    }
    return 0;  // D3D_OK (never D3DERR_TESTINCOMPLETE 0x88760828)
}
#endif

// Multi-core safe Criware ADX/Sofdec lock replacement.
// Original Xbox Criware ADXM_Lock (0x0019DB80) used non-atomic global lock_count + SetThreadPriority(15)
// + SuspendThread, assuming single-core execution. On multi-core ARM64, concurrent threads raced on
// lock_count and saved_priority, causing ADXM_UnlockAll (0x001A1DA0) to spin forever when skipping FMVs.
namespace {
std::recursive_mutex g_adxm_mutex;
thread_local int g_adxm_depth = 0;
thread_local int g_sj_depth = 0;
}  // namespace

#if defined(HAS_SH2_ADXM_Lock) && HAS_SH2_ADXM_Lock
HLE_CDECL(SH2_ADXM_Lock) {
    g_adxm_mutex.lock();
    ++g_adxm_depth;
    W32(0x00E015ECu, uint32_t(g_adxm_depth));
    return 0;
}
#endif

#if defined(HAS_SH2_ADXM_Unlock) && HAS_SH2_ADXM_Unlock
HLE_CDECL(SH2_ADXM_Unlock) {
    if (g_adxm_depth > 0) {
        --g_adxm_depth;
        W32(0x00E015ECu, uint32_t(g_adxm_depth));
        g_adxm_mutex.unlock();
    }
    return 0;
}
#endif

#if defined(HAS_SH2_ADXM_UnlockAll) && HAS_SH2_ADXM_UnlockAll
HLE_CDECL(SH2_ADXM_UnlockAll) {
    int count = g_adxm_depth;
    while (g_adxm_depth > 0) {
        --g_adxm_depth;
        W32(0x00E015ECu, uint32_t(g_adxm_depth));
        g_adxm_mutex.unlock();
    }
    return uint32_t(count);
}
#endif

#if defined(HAS_SH2_ADXM_RelockAll) && HAS_SH2_ADXM_RelockAll
HLE_CDECL(SH2_ADXM_RelockAll) {
    int32_t count = int32_t(a[0]);
    for (int32_t i = 0; i < count; ++i) {
        g_adxm_mutex.lock();
        ++g_adxm_depth;
        W32(0x00E015ECu, uint32_t(g_adxm_depth));
    }
    return 0;
}
#endif

// Multi-core safe Criware Stream Joint (SJ) lock replacement (0x001A0AB0 / 0x001A0AD0).
// Original Xbox Criware SJ_Lock only incremented a plain counter [0x00E01658] with no mutex,
// relying on single-core preemption. On multi-core ARM64, concurrent SJ_GetChunk (0x0019BEC0)
// and SJ_PutChunk raced on the ring-buffer counters when streaming AIX BGM (bgm_114_b.aix /
// bgm_115.aix), misaligning chunks and hitting Criware's infinite halt loop (0x0019CB20/22).
// Sharing g_adxm_mutex guarantees mutual exclusion across all Criware threads with zero AB-BA risk.
#if defined(HAS_SH2_SJ_Lock) && HAS_SH2_SJ_Lock
HLE_CDECL(SH2_SJ_Lock) {
    g_adxm_mutex.lock();
    int prev = g_sj_depth++;
    W32(0x00E01658u, uint32_t(g_sj_depth));
    return uint32_t(prev);
}
#endif

#if defined(HAS_SH2_SJ_Unlock) && HAS_SH2_SJ_Unlock
HLE_CDECL(SH2_SJ_Unlock) {
    if (g_sj_depth > 0) {
        --g_sj_depth;
        W32(0x00E01658u, uint32_t(g_sj_depth));
        g_adxm_mutex.unlock();
    }
    return uint32_t(g_sj_depth);
}
#endif

// Serialize AIX demuxer execution (0x0019CBC0 / 0x0019CC00) under g_adxm_mutex so the window
// between SJ_GetChunk and SJ_SplitChunk inside 0x0019C930 is atomic across all Criware threads.
#if defined(HAS_SH2_AIXP_ExecHndl) && HAS_SH2_AIXP_ExecHndl
HLE_CDECL(SH2_AIXP_ExecHndl) {
    std::lock_guard<std::recursive_mutex> lk(g_adxm_mutex);
    uint32_t h = a[0];
    if (!h || !mem::IsCommitted(h + 4u)) return 0;
    uint8_t state = G<uint8_t>(h + 1u);
    if (state == 1u) {
        CallGuest(ctx, 0x0019C880u, {h});
    } else if (state == 2u && G<uint8_t>(h + 3u) == 0u) {
        uint32_t r = CallGuest(ctx, 0x0019C930u, {h});
        if (int32_t(r) == -1) CallGuest(ctx, 0x0019C930u, {h});
    }
    return 0;
}
#endif

#if defined(HAS_SH2_AIXP_ExecServer) && HAS_SH2_AIXP_ExecServer
HLE_CDECL(SH2_AIXP_ExecServer) {
    std::lock_guard<std::recursive_mutex> lk(g_adxm_mutex);
    for (uint32_t h = 0x00E2B640u; h < 0x00E2C9A0u; h += 0x4D8u) {
        if (!mem::IsCommitted(h + 4u)) break;
        if (G<uint8_t>(h) != 1u) continue;
        uint8_t state = G<uint8_t>(h + 1u);
        if (state == 1u) {
            CallGuest(ctx, 0x0019C880u, {h});
        } else if (state == 2u && G<uint8_t>(h + 3u) == 0u) {
            uint32_t r = CallGuest(ctx, 0x0019C930u, {h});
            if (int32_t(r) == -1) CallGuest(ctx, 0x0019C930u, {h});
        }
    }
    return 0;
}
#endif

// Serialize Criware ADXT_ExecServer (0x00191D30) and ADXD_ExecServer (0x00196670) under g_adxm_mutex
// so the background ADXM worker thread (0x0019DCB0 -> 0x00194A50 -> 0x00191D30 -> 0x00196670 -> 0x00195FC0)
// cannot race with the main thread destroying/restarting BGM/voice SJ streams during cutscene transitions.
#if defined(HAS_SH2_ADXT_ExecServer) && HAS_SH2_ADXT_ExecServer
HLE_CDECL(SH2_ADXT_ExecServer) {
    std::lock_guard<std::recursive_mutex> lk(g_adxm_mutex);
    CallGuest(ctx, 0x001982F0u, {});
    CallGuest(ctx, 0x00196670u, {});
    W32(0x00DFEE60u, 0u);
    CallGuest(ctx, 0x001933D0u, {});
    W32(0x00DFEE68u, 0u);
    CallGuest(ctx, 0x00195460u, {});
    W32(0x00DFEE6Cu, 0u);
    for (uint32_t esi = 0x00E32F00u; esi < 0x00E33940u; esi += 0xA4u) {
        if (!mem::IsCommitted(esi + 4u)) break;
        if (G<uint8_t>(esi) == 1u) {
            CallGuest(ctx, 0x00197AE0u, {esi});
        }
    }
    CallGuest(ctx, 0x001967C0u, {});
    CallGuest(ctx, 0x00196B70u, {});
    W32(0x00DFEE70u, 0u);
    W32(0x00DFEE5Cu, 0u);
    return 0;
}
#endif

#if defined(HAS_SH2_ADXD_ExecServer) && HAS_SH2_ADXD_ExecServer
HLE_CDECL(SH2_ADXD_ExecServer) {
    std::lock_guard<std::recursive_mutex> lk(g_adxm_mutex);
    for (uint32_t esi = 0x00E315C0u; esi < 0x00E31F80u; esi += 0x9Cu) {
        if (!mem::IsCommitted(esi + 0x10u)) break;
        if (G<uint8_t>(esi) != 1u) continue;
        uint8_t st = G<uint8_t>(esi + 1u);
        if (st == 2u) {
            uint32_t edi = R32(esi + 4u);
            if (!edi || !mem::IsCommitted(edi + 0xAAu)) continue;
            if (CallGuest(ctx, 0x001A0F40u, {edi}) == 0u) {
                CallGuest(ctx, 0x001964E0u, {esi});
            }
            CallGuest(ctx, 0x001A1400u, {edi});
            if (CallGuest(ctx, 0x001A0F40u, {edi}) == 3u) {
                uint32_t sj = R32(esi + 8u);
                uint32_t vtbl = (sj && mem::IsCommitted(sj + 4u)) ? R32(sj) : 0u;
                if (vtbl && mem::IsCommitted(vtbl + 0x24u)) {
                    CallGuest(ctx, 0x00195FC0u, {esi});
                }
            }
            if (G<uint16_t>(edi + 0xA8u) == 0x0Au) {
                CallGuest(ctx, 0x00196140u, {esi});
            }
        } else if (st == 1u) {
            CallGuest(ctx, 0x00195DC0u, {esi});
        }
    }
    return 0;
}
#endif

// Original XBE bug in sub_00050F80 (called only from sub_0005AB70 @ 0x0005AC0E):
// sub_0005AB70 passes a stack-allocated array of Light* pointers (&esp+0x10), but sub_00050F80
// iterated it as an array of 0x98-byte Light structs (ecx += 0x98), reading past the thread stack
// guard page (0xD0060000) and crashing with SIGSEGV as soon as >= 2 lights are active (e.g. ca stage).
#if defined(HAS_SH2_LightDbg_00050F80) && HAS_SH2_LightDbg_00050F80
HLE_CDECL(SH2_LightDbg_00050F80) {
    int32_t esi = int32_t(R32(0x004B4790u));
    W32(0x004B4790u, uint32_t(esi + 1));
    uint32_t ptr_arr = a[0];
    int32_t count = int32_t(a[1]);
    if (esi == 0 && count > 0 && ptr_arr && mem::IsCommitted(ptr_arr)) {
        for (int32_t i = 0; i < count && i < 12; ++i) {
            uint32_t slot = 0x004B4798u + uint32_t(i) * 16u;
            if (!mem::IsCommitted(slot + 6u)) break;
            W16(slot + 4u, 1u);
            uint32_t val = 0;
            uint32_t elem_ptr_va = ptr_arr + uint32_t(i) * 4u;
            if (mem::IsCommitted(elem_ptr_va)) {
                uint32_t light_va = R32(elem_ptr_va);
                if (light_va && mem::IsCommitted(light_va + 0x1Cu)) {
                    val = R32(light_va + 0x1Cu);
                }
            }
            W32(slot, val);
        }
    }
    return 0;
}
#endif

// SH2's VBlank divider setter (0x0013A470 -> byte [0x00DF567F]):
// SH2 sets 2 (30 FPS) in gameplay and 1 (60 FPS) in menus, while its delta-time engine (0x0011BCA0)
// natively scales by actual elapsed vblanks (byte [0x00DF5680] / 60.0f). Unlocking to 1 gives true 60 FPS!
#if defined(HAS_SH2_SetVBlankDivider) && HAS_SH2_SetVBlankDivider
HLE_CDECL(SH2_SetVBlankDivider) {
    uint8_t req = uint8_t(a[0] & 0xFFu);
    g_sh2_game_vblank_div = req ? req : 1u;
    SyncSh2VBlankDiv();
    return 0;
}
#endif

// Optional Free TPP (Over-The-Shoulder) Camera override hooking SH2's camCommit (0x001371A0).
// Automatically yields to SH2's original camera during cutscenes, scripted events, inspect views,
// menus, and maps (only engages when cam_mode==0 and cam_mv.flags bits 0..1 are clear).
#if defined(HAS_SH2_CamCommit) && HAS_SH2_CamCommit
namespace {
struct TppCamState {
    bool active = false;
    bool ever_init = false;
    bool has_game_cam = false;
    float target_yaw = 0.0f;
    float target_pitch = -0.04f;
    float smooth_yaw = 0.0f;
    float smooth_pitch = -0.04f;
    float smooth_dist = 920.0f;
    float spx = 0.0f, spy = 0.0f, spz = 0.0f;
    float prev_px = 0.0f, prev_py = 0.0f, prev_pz = 0.0f;
    float smooth_side = 340.0f;
    float game_ex = 0.0f, game_ey = 0.0f, game_ez = 0.0f;
    float game_tx = 0.0f, game_ty = 0.0f, game_tz = 0.0f;
    float blend_start_ex = 0.0f, blend_start_ey = 0.0f, blend_start_ez = 0.0f;
    float blend_start_tx = 0.0f, blend_start_ty = 0.0f, blend_start_tz = 0.0f;
    float blend_t = 1.0f;  // 0..1 smooth ease from game/door camera into TPP
    float wall_hold = 0.0f;  // hysteresis hold timer (eliminates hallway jedag-jedug pumping!)
    float side_hold = 0.0f;
    float swipe_hold = 0.0f;
    uint32_t prev_cam_ptr = 0;
    uint8_t prev_stage = 0xFFu;
    std::chrono::steady_clock::time_point last_t{};
};
TppCamState g_tpp;

inline float ReadGuestF32(uint32_t va) {
    float v = 0.0f;
    uint32_t raw = R32(va);
    std::memcpy(&v, &raw, 4);
    return v;
}
inline void WriteGuestF32(uint32_t va, float v) {
    uint32_t raw = 0;
    std::memcpy(&raw, &v, 4);
    W32(va, raw);
}
inline float WrapAngle(float a) {
    constexpr float kPi = 3.14159265358979323846f;
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

// Raycast against ALL FIVE of Silent Hill 2's native .cld collision layers via clCheckLine (sub_00063280, mode=2
// -> sub_000626F0: checks +0x20 solid walls/floors, +0x60 fences/gates/player-blockers, +0xA0 room partitions,
// +0xE0 camera/door/gate colliders, and +0x120 boxes/furniture/railings/hedges).
// Previously calling sub_00062250 (bullet raycast) only checked 2 of 5 layers and passed straight through fences & walls!
inline bool Sh2RaycastWall(X86Context& ctx,
                           float x0, float y0, float z0,
                           float x1, float y1, float z1,
                           float& hx, float& hy, float& hz) {
    uint32_t old_esp = ctx.esp;
    if (old_esp < 0x10000u + 192u || !mem::IsCommitted(old_esp - 192u)) return false;
    ctx.esp = (old_esp - 160u) & ~15u;
    const uint32_t hit_va = ctx.esp;        // CL_HIT (0x28 bytes): [0]=hit_type(1=wall/fence,2=prop,3=chara), [4..16]=pos
    const uint32_t p0_va  = ctx.esp + 64u;  // float[4] start
    const uint32_t p1_va  = ctx.esp + 80u;  // float[4] end
    W32(hit_va, 0u);
    WriteGuestF32(p0_va + 0u, x0);
    WriteGuestF32(p0_va + 4u, y0);
    WriteGuestF32(p0_va + 8u, z0);
    WriteGuestF32(p0_va + 12u, 1.0f);
    WriteGuestF32(p1_va + 0u, x1);
    WriteGuestF32(p1_va + 4u, y1);
    WriteGuestF32(p1_va + 8u, z1);
    WriteGuestF32(p1_va + 12u, 1.0f);
    uint32_t player = mem::IsCommitted(0x00E6A9E0u) ? R32(0x00E6A9E0u) : 0u;
    // Exact cdecl ABI of sub_00063280 (clCheckLine): (CL_HIT* hit, SubCharacter* exclude, float* p0, float* p1, uint32_t mode)
    CallGuest(ctx, 0x00063280u, {hit_va, player, p0_va, p1_va, 2u});
    uint32_t hit = R32(hit_va);
    bool is_world = (hit == 1u || hit == 2u);
    if (is_world) {
        hx = ReadGuestF32(hit_va + 4u);
        hy = ReadGuestF32(hit_va + 8u);
        hz = ReadGuestF32(hit_va + 12u);
    }
    ctx.esp = old_esp;
    return is_world && std::isfinite(hx) && std::isfinite(hy) && std::isfinite(hz);
}
}  // namespace

HLE_CDECL(SH2_CamCommit) {
    static float s_fov_base_dist = 0.0f;
    static float s_fov_applied_dist = 0.0f;
    g_sh2_last_cam_commit_present = g_sh2_present_counter;

    bool in_gameplay = mem::IsCommitted(0x00FF7F90u) &&
                       mem::IsCommitted(0x00FED880u) &&
                       R32(0x00FF7F90u) == 0u &&
                       (R32(0x00FED7C8u) & 3u) == 0u &&
                       R32(0x00FED7C0u) != 0u;

    bool want_tpp = (br::config::Current().camera_mode == 1u) && in_gameplay;

    if (want_tpp) {
        float px = ReadGuestF32(0x00FF7F30u);
        float py = ReadGuestF32(0x00FF7F34u);
        float pz = ReadGuestF32(0x00FF7F38u);
        float p_yaw = ReadGuestF32(0x00FF7F44u);

        if (std::isfinite(px) && std::isfinite(py) && std::isfinite(pz) && std::isfinite(p_yaw)) {
            auto now = std::chrono::steady_clock::now();
            float raw_dt = g_tpp.active
                               ? std::chrono::duration<float>(now - g_tpp.last_t).count()
                               : 0.016f;
            float dt = std::clamp(raw_dt, 0.001f, 0.05f);
            g_tpp.last_t = now;

            float drag_dx = 0.0f, drag_dy = 0.0f, rx = 0.0f, ry = 0.0f;
            bool l2 = false;
            br::pad::ConsumeCameraInput(drag_dx, drag_dy, rx, ry, l2);

            uint32_t cur_cam_ptr = R32(0x00FED7C0u);
            uint8_t cur_stage = mem::IsCommitted(0x00E90040u)
                                    ? *reinterpret_cast<const uint8_t*>(HostPtr(0x00E90040u))
                                    : 0xFFu;
            float move_jump = std::hypot(px - g_tpp.prev_px, pz - g_tpp.prev_pz);
            // Distinguish true room/door loads (teleport/stage change) from continuous doorway walking
            // or same-room resumes (locked door, item pickup, cutscene). Never snap just because SH2's
            // internal .cam zone pointer changed while walking down a hallway!
            bool room_warp = !g_tpp.ever_init ||
                             cur_stage != g_tpp.prev_stage ||
                             move_jump > 450.0f ||
                             std::fabs(py - g_tpp.prev_py) > 350.0f ||
                             (raw_dt > 0.35f && (move_jump > 100.0f || cur_cam_ptr != g_tpp.prev_cam_ptr));
            bool resume_same_room = !g_tpp.active && !room_warp;
            g_tpp.prev_cam_ptr = cur_cam_ptr;
            g_tpp.prev_stage = cur_stage;

            if (room_warp) {
                g_tpp.target_yaw = g_tpp.smooth_yaw = WrapAngle(p_yaw);
                g_tpp.target_pitch = g_tpp.smooth_pitch = -0.04f;
                g_tpp.spx = px;
                g_tpp.spy = py;
                g_tpp.spz = pz;
                g_tpp.swipe_hold = 0.0f;
                g_tpp.blend_t = 1.0f;
            } else if (resume_same_room) {
                // Smoothly ease from SH2's door/examine/cutscene camera back behind James's shoulder
                g_tpp.target_yaw = WrapAngle(p_yaw);
                g_tpp.smooth_yaw = WrapAngle(p_yaw);
                g_tpp.target_pitch = g_tpp.smooth_pitch = -0.04f;
                g_tpp.spx = px;
                g_tpp.spy = py;
                g_tpp.spz = pz;
                g_tpp.swipe_hold = 0.0f;
                if (g_tpp.has_game_cam) {
                    float gd = std::hypot(g_tpp.game_ex - px, g_tpp.game_ez - pz);
                    if (std::isfinite(gd) && gd < 3500.0f) {
                        g_tpp.blend_start_ex = g_tpp.game_ex;
                        g_tpp.blend_start_ey = g_tpp.game_ey;
                        g_tpp.blend_start_ez = g_tpp.game_ez;
                        g_tpp.blend_start_tx = g_tpp.game_tx;
                        g_tpp.blend_start_ty = g_tpp.game_ty;
                        g_tpp.blend_start_tz = g_tpp.game_tz;
                        g_tpp.blend_t = 0.0f;
                    } else {
                        g_tpp.blend_t = 1.0f;
                    }
                } else {
                    g_tpp.blend_t = 1.0f;
                }
            } else {
                constexpr float kTouchSens = 0.0046f;
                constexpr float kStickSens = 2.40f;
                float yaw_input = drag_dx * kTouchSens + rx * kStickSens * dt;
                float pitch_input = -drag_dy * kTouchSens + ry * (kStickSens * 0.65f) * dt;

                if (std::fabs(yaw_input) > 1e-4f) {
                    g_tpp.target_yaw = WrapAngle(g_tpp.target_yaw + yaw_input);
                    g_tpp.swipe_hold = 0.22f;  // Hold smooth body steering across touch-packet gaps
                } else if (g_tpp.swipe_hold > 0.0f) {
                    g_tpp.swipe_hold = std::max(0.0f, g_tpp.swipe_hold - dt);
                }

                g_tpp.target_pitch = std::clamp(g_tpp.target_pitch + pitch_input, -0.42f, 0.32f);

                // When actively swiping/RS-turning, steer James's body smoothly with smooth_yaw;
                // otherwise gently spring-follow behind James's body when turning via Left Analog!
                if (g_tpp.swipe_hold > 0.0f) {
                    float a_rot = 1.0f - std::exp(-24.0f * dt);
                    g_tpp.smooth_yaw = WrapAngle(g_tpp.smooth_yaw + WrapAngle(g_tpp.target_yaw - g_tpp.smooth_yaw) * a_rot);
                    uint32_t player = mem::IsCommitted(0x00E6A9E0u) ? R32(0x00E6A9E0u) : 0u;
                    if (player && mem::IsCommitted(player + 0x34u)) {
                        WriteGuestF32(player + 0x30u, g_tpp.smooth_yaw);
                        WriteGuestF32(0x00FF7F44u, g_tpp.smooth_yaw);
                    }
                } else {
                    float follow_rate = l2 ? 12.0f : 7.5f;
                    float a_follow = 1.0f - std::exp(-follow_rate * dt);
                    g_tpp.target_yaw = WrapAngle(g_tpp.target_yaw + WrapAngle(p_yaw - g_tpp.target_yaw) * a_follow);
                    float a_rot = 1.0f - std::exp(-18.0f * dt);
                    g_tpp.smooth_yaw = WrapAngle(g_tpp.smooth_yaw + WrapAngle(g_tpp.target_yaw - g_tpp.smooth_yaw) * a_rot);
                }

                if (l2) {
                    g_tpp.target_pitch += (-0.04f - g_tpp.target_pitch) * (1.0f - std::exp(-10.0f * dt));
                }
                g_tpp.smooth_pitch += (g_tpp.target_pitch - g_tpp.smooth_pitch) * (1.0f - std::exp(-20.0f * dt));

                // Smooth ONLY James's anchor position; keep eye & orientation 100% locked to smooth_yaw/pitch
                // so fast swipes feel instant and crisp with zero sideways drift!
                float a_pos = 1.0f - std::exp(-20.0f * dt);
                g_tpp.spx += (px - g_tpp.spx) * a_pos;
                g_tpp.spy += (py - g_tpp.spy) * a_pos;
                g_tpp.spz += (pz - g_tpp.spz) * a_pos;
            }

            // SH2 LH row-major RotX(pitch) * RotY(yaw) where -Y is UP and +Z is forward at yaw=0
            const float cy = std::cos(g_tpp.smooth_yaw), sy = std::sin(g_tpp.smooth_yaw);
            const float cp = std::cos(g_tpp.smooth_pitch), sp = std::sin(g_tpp.smooth_pitch);

            float rx_v = cy, ry_v = 0.0f, rz_v = -sy;
            float dx_v = sp * sy, dy_v = cp, dz_v = sp * cy;
            float fx_v = cp * sy, fy_v = -sp, fz_v = cp * cy;

            // Anchor at James's upper-back center (always inside the room; py is waist ~900 mm above floor,
            // head top ~py-890, shoulders ~py-640).
            const float cx = g_tpp.spx;
            const float cy_p = g_tpp.spy - 640.0f;
            const float cz = g_tpp.spz;

            // Step 1: Raycast right-shoulder offset at chest height (py-480) with hysteresis hold (zero jedag-jedug!)
            constexpr float kWantSide = 340.0f;
            constexpr float kSidePad = 220.0f;
            float safe_side = kWantSide;
            {
                float hx = 0.0f, hy = 0.0f, hz = 0.0f;
                const float side_y = g_tpp.spy - 480.0f;
                if (Sh2RaycastWall(ctx, cx, side_y, cz,
                                   cx + rx_v * (kWantSide + kSidePad), side_y, cz + rz_v * (kWantSide + kSidePad),
                                   hx, hy, hz)) {
                    float d_hit = std::hypot(hx - cx, hz - cz);
                    safe_side = std::clamp(d_hit - kSidePad, 0.0f, kWantSide);
                }
            }
            if (room_warp) {
                g_tpp.smooth_side = safe_side;
                g_tpp.side_hold = 0.0f;
            } else if (safe_side < g_tpp.smooth_side) {
                g_tpp.smooth_side = safe_side;
                g_tpp.side_hold = 0.22f;
            } else if (g_tpp.side_hold > 0.0f) {
                g_tpp.side_hold = std::max(0.0f, g_tpp.side_hold - dt);
            } else {
                g_tpp.smooth_side += (safe_side - g_tpp.smooth_side) * (1.0f - std::exp(-4.5f * dt));
            }

            // Step 2: Clean dual-height wall/fence/railing collision probe (shoulder height + waist height)
            // Only 2 rays (fast CPU, zero hallway molding snagging, catches BOTH tall walls & low fences/hedges!).
            constexpr float kBaseDist = 920.0f;
            constexpr float kMinDist = 200.0f;
            constexpr float kWallPad = 240.0f;
            float tx = cx + rx_v * g_tpp.smooth_side;
            float ty = cy_p;
            float tz = cz + rz_v * g_tpp.smooth_side;

            float probe_d = kBaseDist + kWallPad;
            float raw_ey = std::clamp(ty - fy_v * probe_d, g_tpp.spy - 1150.0f, g_tpp.spy - 180.0f);
            float p_ex = tx - fx_v * probe_d;
            float p_ez = tz - fz_v * probe_d;

            float safe_dist = kBaseDist;
            auto check_ray = [&](float sx, float sy_r, float sz, float ex_r, float ey_r, float ez_r) {
                float hx = 0.0f, hy = 0.0f, hz = 0.0f;
                if (Sh2RaycastWall(ctx, sx, sy_r, sz, ex_r, ey_r, ez_r, hx, hy, hz)) {
                    float vx = hx - tx, vy = hy - ty, vz = hz - tz;
                    float along = -(vx * fx_v + vy * fy_v + vz * fz_v);
                    if (along < 0.0f) {
                        along = std::hypot(hx - sx, hz - sz);
                    }
                    safe_dist = std::min(safe_dist, std::clamp(along - kWallPad, kMinDist, kBaseDist));
                }
            };
            // Ray A: James's upper spine -> camera eye (walls, partitions, doors, ceilings)
            check_ray(cx, cy_p, cz, p_ex, raw_ey, p_ez);
            // Ray B: James's waist height (py-260) -> camera XZ (catches low fences, hedges, railings, curbs!)
            check_ray(cx, g_tpp.spy - 260.0f, cz, p_ex, g_tpp.spy - 260.0f, p_ez);

            // Strict zero-clip pull-in + 0.26s hysteresis hold + gentle glide-out (eliminates hallway jedag-jedug!)
            if (room_warp) {
                g_tpp.smooth_dist = safe_dist;
                g_tpp.wall_hold = 0.0f;
            } else if (safe_dist < g_tpp.smooth_dist - 4.0f) {
                g_tpp.smooth_dist = safe_dist;
                g_tpp.wall_hold = 0.26f;
            } else if (g_tpp.wall_hold > 0.0f) {
                g_tpp.wall_hold = std::max(0.0f, g_tpp.wall_hold - dt);
            } else {
                g_tpp.smooth_dist += (safe_dist - g_tpp.smooth_dist) * (1.0f - std::exp(-4.2f * dt));
            }

            // In very tight rooms/hallways, gently reduce shoulder offset so James stays comfortably in frame
            float tight_k = std::clamp((g_tpp.smooth_dist - 200.0f) / 380.0f, 0.20f, 1.0f);
            float eff_side = g_tpp.smooth_side * tight_k;
            tx = cx + rx_v * eff_side;
            tz = cz + rz_v * eff_side;

            float ex = tx - fx_v * g_tpp.smooth_dist;
            float ey = std::clamp(ty - fy_v * g_tpp.smooth_dist, g_tpp.spy - 1150.0f, g_tpp.spy - 180.0f);
            float ez = tz - fz_v * g_tpp.smooth_dist;
            float out_tx = tx;
            float out_ty = ty;
            float out_tz = tz;

            // Step 3: Clean spine-to-final-eye corner guard (1 ray, zero unsmoothed lateral jumping!)
            {
                float hx = 0.0f, hy = 0.0f, hz = 0.0f;
                if (Sh2RaycastWall(ctx, cx, cy_p, cz, ex, ey, ez, hx, hy, hz)) {
                    float vx = ex - cx, vy = ey - cy_p, vz = ez - cz;
                    float vlen = std::sqrt(vx * vx + vy * vy + vz * vz);
                    float hlen = std::sqrt((hx - cx) * (hx - cx) + (hy - cy_p) * (hy - cy_p) + (hz - cz) * (hz - cz));
                    if (vlen > 1.0f && hlen < vlen) {
                        float keep = std::max(0.15f, (hlen - 180.0f) / vlen);
                        ex = cx + vx * keep;
                        ey = cy_p + vy * keep;
                        ez = cz + vz * keep;
                    }
                }
            }

            // If resuming from a same-room door/examine/cutscene camera, smoothly ease (cubic smoothstep)
            // over 0.38s into our TPP over-the-shoulder view with wall-collision safety!
            if (g_tpp.blend_t < 1.0f) {
                g_tpp.blend_t = std::min(1.0f, g_tpp.blend_t + dt / 0.38f);
                float u = g_tpp.blend_t;
                float s = u * u * (3.0f - 2.0f * u);
                ex = g_tpp.blend_start_ex + (ex - g_tpp.blend_start_ex) * s;
                ey = g_tpp.blend_start_ey + (ey - g_tpp.blend_start_ey) * s;
                ez = g_tpp.blend_start_ez + (ez - g_tpp.blend_start_ez) * s;
                out_tx = g_tpp.blend_start_tx + (out_tx - g_tpp.blend_start_tx) * s;
                out_ty = g_tpp.blend_start_ty + (out_ty - g_tpp.blend_start_ty) * s;
                out_tz = g_tpp.blend_start_tz + (out_tz - g_tpp.blend_start_tz) * s;

                // Keep blended eye clear of walls
                float hx = 0.0f, hy = 0.0f, hz = 0.0f;
                if (Sh2RaycastWall(ctx, cx, cy_p, cz, ex, ey, ez, hx, hy, hz)) {
                    float vx = ex - cx, vy = ey - cy_p, vz = ez - cz;
                    float vlen = std::sqrt(vx * vx + vy * vy + vz * vz);
                    float hlen = std::sqrt((hx - cx) * (hx - cx) + (hy - cy_p) * (hy - cy_p) + (hz - cz) * (hz - cz));
                    if (vlen > 1.0f && hlen < vlen) {
                        float keep = std::max(0.15f, (hlen - 180.0f) / vlen);
                        ex = cx + vx * keep;
                        ey = cy_p + vy * keep;
                        ez = cz + vz * keep;
                    }
                }

                // Rebuild orthonormal SH2 LH basis (right, down, forward) from (out_target - eye)
                float dfx = out_tx - ex, dfy = out_ty - ey, dfz = out_tz - ez;
                float flen = std::sqrt(dfx * dfx + dfy * dfy + dfz * dfz);
                if (flen > 1e-3f) {
                    fx_v = dfx / flen;
                    fy_v = dfy / flen;
                    fz_v = dfz / flen;
                    // right = normalize(cross(fwd, world_up=(0,-1,0))) = normalize(fz, 0, -fx)
                    float rlen = std::hypot(fz_v, fx_v);
                    if (rlen > 1e-4f) {
                        rx_v = fz_v / rlen;
                        ry_v = 0.0f;
                        rz_v = -fx_v / rlen;
                    }
                    // down = cross(fwd, right)
                    dx_v = fy_v * rz_v - fz_v * ry_v;
                    dy_v = fz_v * rx_v - fx_v * rz_v;
                    dz_v = fx_v * ry_v - fy_v * rx_v;
                }
            }

            // Reset sub_00137A20 base lookAt struct (0x00FED640..0x00FED664) to identity (0,0,0)->(0,0,1), roll=0,
            // and matrix ptr = 0x00FED668 so room-exit cameras (e.g. exiting toilet er01 -> ob01) NEVER multiply
            // with our TPP matrix or early-return with dist==0!
            WriteGuestF32(0x00FED640u, 0.0f);
            WriteGuestF32(0x00FED644u, 0.0f);
            WriteGuestF32(0x00FED648u, 0.0f);
            WriteGuestF32(0x00FED64Cu, 0.0f);
            WriteGuestF32(0x00FED650u, 0.0f);
            WriteGuestF32(0x00FED654u, 0.0f);
            WriteGuestF32(0x00FED658u, 1.0f);
            WriteGuestF32(0x00FED65Cu, 0.0f);
            WriteGuestF32(0x00FED660u, 0.0f);
            W32(0x00FED664u, 0x00FED668u);

            // Write Camera-to-World matrix into 0x00FED66C (exact layout expected by 0x00137A20)
            W32(0x00FED668u, 0u);
            W32(0x00FED6F0u, 0u);
            const float mtx[16] = {
                rx_v, ry_v, rz_v, 0.0f,
                dx_v, dy_v, dz_v, 0.0f,
                fx_v, fy_v, fz_v, 0.0f,
                ex,   ey,   ez,   1.0f,
            };
            std::memcpy(HostPtr(0x00FED66Cu), mtx, sizeof(mtx));

            // Keep cam_mv pos/itr/angles in sync for volumetric fog (sub_00131BD0 -> sub_001C13B0),
            // audio listener, and 2D-type controls:
            //   0x00FED81C..28 = cam_pos (ex, ey, ez, 1)
            //   0x00FED858..64 = cam_itr (tx, ty, tz, 1)
            //   0x00FED870..78 = cam_ang (pitch, yaw, roll in radians — NOT target position!)
            WriteGuestF32(0x00FED81Cu, ex);
            WriteGuestF32(0x00FED820u, ey);
            WriteGuestF32(0x00FED824u, ez);
            WriteGuestF32(0x00FED858u, out_tx);
            WriteGuestF32(0x00FED85Cu, out_ty);
            WriteGuestF32(0x00FED860u, out_tz);
            WriteGuestF32(0x00FED870u, g_tpp.smooth_pitch);
            WriteGuestF32(0x00FED874u, g_tpp.smooth_yaw);
            WriteGuestF32(0x00FED878u, 0.0f);

            g_tpp.prev_px = px;
            g_tpp.prev_py = py;
            g_tpp.prev_pz = pz;
            g_tpp.active = true;
            g_tpp.ever_init = true;
        }
    } else {
        g_tpp.active = false;
    }

    // Apply user-configured Field of View (FOV) cleanly via BOTH:
    //   - 0x00FED600 (master camera ScreenDist, copied into 0x00FF80B8 by loc_000F1780 right before drawing!)
    //   - 0x00FF80B8 (renderer ScreenDist, rebuilt into projection 0xFF8178/0xFED4E0 via sub_00137420)
    // Restores original ScreenDist during cutscenes or when set to Default (0).
    if (mem::IsCommitted(0x00FED600u) && mem::IsCommitted(0x00FF80B8u) && mem::IsCommitted(0x00FF838Au)) {
        float cur_cam_dist = ReadGuestF32(0x00FED600u);
        float cur_ren_dist = ReadGuestF32(0x00FF80B8u);
        float ref_dist = (std::isfinite(cur_cam_dist) && cur_cam_dist > 10.0f && cur_cam_dist < 10000.0f)
                             ? cur_cam_dist
                             : cur_ren_dist;
        if (std::isfinite(ref_dist) && ref_dist > 10.0f && ref_dist < 10000.0f) {
            if (s_fov_base_dist <= 0.0f || std::fabs(ref_dist - s_fov_applied_dist) > 0.05f) {
                s_fov_base_dist = ref_dist;
                s_fov_applied_dist = ref_dist;
            }
            uint32_t fov_cfg = br::config::Current().camera_fov;
            float target_dist = s_fov_base_dist;
            if (want_tpp) {
                // In TPP mode, ALWAYS use a constant base ScreenDist (512.0f) instead of SH2's hidden
                // per-zone fixed-camera ScreenDist (which jumps randomly between 380 and 640 every few
                // steps down apartment hallways, causing sudden zoom-in/zoom-out!).
                if (fov_cfg >= 40u && fov_cfg <= 100u) {
                    float half_rad = float(fov_cfg) * (0.5f * 3.1415926535f / 180.0f);
                    float tan_half = std::tan(half_rad);
                    if (tan_half > 0.1f) {
                        target_dist = std::clamp(512.0f * (0.5f / tan_half), 180.0f, 920.0f);
                    }
                } else {
                    target_dist = 475.0f;  // Constant ~53.5 deg vFOV at 920mm: full head clearance + tighter RE2R/SH2R OTS framing!
                }
            } else if (in_gameplay && fov_cfg >= 40u && fov_cfg <= 100u) {
                // Native SH2 ScreenDist = 512 => tan(fovY/2) = 256/512 = 0.5 (~53.1 deg vFOV).
                // Scale proportionally in Fixed Camera mode so zoomed rooms keep relative framing.
                float half_rad = float(fov_cfg) * (0.5f * 3.1415926535f / 180.0f);
                float tan_half = std::tan(half_rad);
                if (tan_half > 0.1f) {
                    target_dist = std::clamp(s_fov_base_dist * (0.5f / tan_half), 140.0f, 980.0f);
                }
            }
            if (std::fabs(cur_cam_dist - target_dist) > 0.05f || std::fabs(cur_ren_dist - target_dist) > 0.05f) {
                WriteGuestF32(0x00FED600u, target_dist);
                WriteGuestF32(0x00FF80B8u, target_dist);
                *reinterpret_cast<uint8_t*>(HostPtr(0x00FF838Au)) = 1u;
                CallGuest(ctx, 0x00137420u, {});
                s_fov_applied_dist = target_dist;
            }
        }
    }

    // Original 0x001371A0 (camCommit): builds View (0xFED4A0), View*Proj (0xFED520), camGetPos/Itr
    CallGuest(ctx, 0x00137A20u, {0x00FED640u});
    W32(0x00FED790u, R32(0x00FED730u));
    W32(0x00FED794u, R32(0x00FED734u));
    W32(0x00FED798u, R32(0x00FED738u));
    W32(0x00FED79Cu, R32(0x00FED73Cu));
    CallGuest(ctx, 0x00138A20u, {0x00FED7A0u, 0x00FED700u});

    // When SH2's native camera is active (cutscene / door check / item inspect), capture its live
    // world eye & target so returning to TPP in the same room can smoothly ease into position.
    if (!want_tpp && mem::IsCommitted(0x00FED81Cu) && mem::IsCommitted(0x00FED864u)) {
        float gx = ReadGuestF32(0x00FED81Cu);
        float gy = ReadGuestF32(0x00FED820u);
        float gz = ReadGuestF32(0x00FED824u);
        float gtx = ReadGuestF32(0x00FED858u);
        float gty = ReadGuestF32(0x00FED85Cu);
        float gtz = ReadGuestF32(0x00FED860u);
        if (std::isfinite(gx) && std::isfinite(gy) && std::isfinite(gz) &&
            std::isfinite(gtx) && std::isfinite(gty) && std::isfinite(gtz) &&
            (std::fabs(gx - gtx) + std::fabs(gy - gty) + std::fabs(gz - gtz)) > 1.0f) {
            g_tpp.game_ex = gx;
            g_tpp.game_ey = gy;
            g_tpp.game_ez = gz;
            g_tpp.game_tx = gtx;
            g_tpp.game_ty = gty;
            g_tpp.game_tz = gtz;
            g_tpp.has_game_cam = true;
        }
    }
    return 0;
}
#endif
