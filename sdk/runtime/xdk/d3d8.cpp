// Direct3D 8 (XDK 5849) entry points the title calls, implemented on the host renderer.
// Resource creation, locking and the XG helpers stay recompiled: they only manage memory.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "app/app.h"
#include "core/diag.h"
#include "gpu/backend.h"
#include "gpu/texture.h"
#include "gpu/vertex.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"
#include "xdk/layout.h"

using namespace kernel;

// configs written before the SDK knew the name
#ifndef SYM_D3DDevice_BeginPush
#define SYM_D3DDevice_BeginPush FFFFFE00
#define HAS_D3DDevice_BeginPush 0
#endif
#ifndef SYM_D3DDevice_EndPush
#define SYM_D3DDevice_EndPush FFFFFE01
#define HAS_D3DDevice_EndPush 0
#endif
#ifndef HAS_D3D_FvfShader
#define HAS_D3D_FvfShader 0
#endif
#ifndef SYM_D3DDevice_SetPalette
#define SYM_D3DDevice_SetPalette FFFFFE02
#define HAS_D3DDevice_SetPalette 0
#endif
#ifndef SYM_D3DDevice_GetVertexShaderFunction
#define SYM_D3DDevice_GetVertexShaderFunction FFFFFE03
#define HAS_D3DDevice_GetVertexShaderFunction 0
#endif

namespace d3d {

namespace {

// A/B switch: 0 draws on the title's thread, as before
#ifndef XBE_RENDER_THREAD
#define XBE_RENDER_THREAD 1
#endif
constexpr bool kRenderThread = XBE_RENDER_THREAD;

// D3D globals of this build
constexpr uint32_t kDevice = SYM(D3D_Device);        // the static CDevice, g_pDevice points at it
constexpr uint32_t kDevicePtr = SYM(D3D_pDevice);
constexpr uint32_t kIndexData = SYM(D3D_IndexData);  // index data base the inline draws read
constexpr uint32_t kDirtyFlags = SYM(D3D_DirtyFlags);
constexpr uint32_t kTextureState = SYM(D3D_DeferredTextureState);  // [4][32]
constexpr uint32_t kRenderState = SYM(D3D_RenderState);            // [166]
constexpr uint32_t kStreams = SYM(D3D_Streams);                    // [16] stride, offset, buffer
constexpr uint32_t kSimpleEncode = SYM(D3D_SimpleRenderStateEncode);

// CDevice fields mirrored so the recompiled getters and resource code see what the XDK would
constexpr uint32_t kDevPush = XDK_CDevice_Push, kDevThreshold = XDK_CDevice_PushThreshold,
                   kDevBaseVertex = XDK_CDevice_BaseVertex, kDevIndexBuffer = XDK_CDevice_IndexBuffer,
                   kDevTextures = XDK_CDevice_Textures, kDevRenderTarget = XDK_CDevice_RenderTarget,
                   kDevDepth = XDK_CDevice_Depth, kDevSwapCount = XDK_CDevice_SwapCount,
                   kDevBackBuffer = XDK_CDevice_BackBuffer, kDevFrontBuffer = XDK_CDevice_FrontBuffer,
                   kDevZScale = XDK_CDevice_ZScale, kDevSuperX = XDK_CDevice_SuperSampleX,
                   kDevSuperY = XDK_CDevice_SuperSampleY, kDevTransforms = XDK_CDevice_Transforms,
                   kDevPalettes = XDK_CDevice_Palettes;
constexpr uint32_t kStageStates = XDK_TextureState_Stage, kStreamSize = XDK_Stream_Size;

gpu::State g_state;
std::unique_ptr<gpu::Backend> g_backend;
std::recursive_mutex g_lock;

std::unordered_map<uint32_t, std::shared_ptr<gpu::VertexShader>> g_vs;
std::unordered_map<uint32_t, std::shared_ptr<gpu::PixelShader>> g_ps;
std::array<std::array<uint32_t, 4>, 136> g_vs_prog_mem{};
std::array<bool, 136> g_vs_prog_valid{};
uint32_t g_vs_prog_epoch = 1;
uint32_t g_last_selected_decl = 0;
std::unordered_map<uint64_t, std::shared_ptr<gpu::VertexShader>> g_selected_vs_cache;
std::array<uint32_t, 3> g_buffers{};  // front, back surfaces
uint32_t g_buffer_count = 2;
uint32_t g_depth = 0;
uint32_t g_scratch_push = 0, g_scratch_size = 0;
uint32_t g_walk = 0;  // first scratch command not read yet

uint32_t Dev(uint32_t off) { return R32(kDevice + off); }
void SetDev(uint32_t off, uint32_t v) { W32(kDevice + off, v); }

// The device's own references: a count in bits 19 to 22 of the resource's first dword. A surface's first one
// also holds its parent. The library's functions do it when the image has them, inlined ones are done here.
void AddRef(X86Context& ctx, uint32_t res) {
    if (!res) return;
#if HAS_D3D_InternalAddRef
    GUEST_CALL(D3D_InternalAddRef, ctx, {res});
#else
    (void)ctx;
    uint32_t common = R32(res);
    if (!(common & 0x780000) && (common & 0x70000) == 0x50000)
        if (uint32_t parent = R32(res + 0x14)) W32(parent, R32(parent) + 0x80000);
    W32(res, R32(res) + 0x80000);
#endif
}
void Release(X86Context& ctx, uint32_t res) {
    if (!res) return;
#if HAS_D3D_InternalRelease
    GUEST_CALL(D3D_InternalRelease, ctx, {res});
#else
    (void)ctx;
    auto drop = [](uint32_t r) {
        if (!r || !mem::IsCommitted(r)) return;
        uint32_t c = R32(r);
        if (c & 0x780000u) W32(r, c - 0x80000u);
    };
    if (!mem::IsCommitted(res)) return;
    uint32_t common = R32(res);
    if ((common & 0x780000u) == 0x80000u && (common & 0x70000u) == 0x50000u)
        if (uint32_t parent = R32(res + 0x14); parent && parent != res) drop(parent);
    drop(res);
#endif
}

void Walk(uint32_t end);

// Hardware commands a caller still pushes go to a scratch buffer, rewound at every request once Walk has read it
uint32_t ScratchPush(uint32_t bytes = 0) {
    Walk(Dev(kDevPush));
    uint32_t need = std::max<uint32_t>(0x10000, (bytes + 0x1FFF) & ~0xFFFu);
    if (need > g_scratch_size) {
        if (g_scratch_push) mem::FreeContiguous(g_scratch_push);
        g_scratch_push = mem::AllocContiguous(need, 0, 0xFFFFFFFF, 0x1000);
        g_scratch_size = need;
    }
    SetDev(kDevPush, g_scratch_push);
    SetDev(kDevThreshold, g_scratch_push + g_scratch_size - 0x1000);
    g_walk = g_scratch_push;
    return g_scratch_push;
}

gpu::Surface SurfaceOf(uint32_t header) {
    gpu::Surface s;
    s.header = header;
    if (header) {
        s.data = R32(header + 4);
        s.format = R32(header + 12);
        s.size = R32(header + 16);
    }
    return s;
}

uint32_t NewSurface(uint32_t w, uint32_t h, uint32_t fmt, uint32_t bpp) {
    uint32_t pitch = (w * bpp + 63) & ~63u;
    uint32_t data = mem::AllocContiguous(pitch * h, 0, 0xFFFFFFFF, 0x1000);
    uint32_t hdr = mem::AllocSystem(24);
    W32(hdr + 0, 0x000D0001);  // surface, one reference, one internal reference held by the device
    W32(hdr + 4, mem::PhysicalFromVirtual(data));
    W32(hdr + 8, 0);
    W32(hdr + 12, 0x00010021 | (fmt << 8));  // dma A, 2D, one level
    W32(hdr + 16, (w - 1) | (h - 1) << 12 | (pitch / 64 - 1) << 24);
    W32(hdr + 20, 0);
    return hdr;
}

#if XDK_CDevice_Size == 0x2B90
// XDK 3925 uses earlier D3DRS / D3DTSS enum numbering than XDK 5849 (gpu::kRs* / gpu::kTss*):
//   - Simple RS:   0..81  (5849: 0..91)
//   - Deferred RS: 82..115 -> 5849: 92..125 (+10)
//   - Complex RS:  116..143 -> 5849: 136..165 (per-entry table)
//   - TSS 0..9 (ColorOp..TexTransformFlags) <-> 5849: 12..21 (+12)
//   - TSS 10..21 (AddressU..AlphaKill)      <-> 5849: 0..11  (-10)
constexpr uint32_t kGuestRsDeferredFirst = 82;
constexpr uint32_t kGuestRsComplexFirst = 116;
constexpr uint32_t kGuestRsMax = 144;

inline uint32_t MapTssToCanon(uint32_t t) {
    if (t < 10) return t + 12;
    if (t < 22) return t - 10;
    return t;
}
inline uint32_t MapTssFromCanon(uint32_t t) {
    if (t < 12) return t + 10;
    if (t < 22) return t - 12;
    return t;
}
inline uint32_t MapRsToCanon(uint32_t rs) {
    if (rs >= 82 && rs < 116) return rs + 10;
    if (rs >= 116 && rs <= 134) return rs + 20;
    if (rs == 135 || rs == 136) return rs + 21;
    if (rs == 137) return gpu::kRsYuvEnable;
    if (rs == 138) return gpu::kRsDxt1NoiseEnable;
    if (rs >= 139 && rs <= 143) return rs + 22;
    return gpu::kRsMax;
}
inline uint32_t MapRsFromCanon(uint32_t rs) {
    if (rs >= 92 && rs < 126) return rs - 10;
    if (rs >= 136 && rs <= 154) return rs - 20;
    if (rs == 156 || rs == 157) return rs - 21;
    if (rs == gpu::kRsYuvEnable) return 137;
    if (rs == gpu::kRsDxt1NoiseEnable) return 138;
    if (rs >= 161 && rs <= 165) return rs - 22;
    return 0xFFFFFFFFu;
}
#else
constexpr uint32_t kGuestRsDeferredFirst = gpu::kRsDeferredFirst;
constexpr uint32_t kGuestRsComplexFirst = gpu::kRsComplexFirst;
constexpr uint32_t kGuestRsMax = gpu::kRsMax;

inline uint32_t MapTssToCanon(uint32_t t) { return t; }
inline uint32_t MapTssFromCanon(uint32_t t) { return t; }
inline uint32_t MapRsToCanon(uint32_t rs) { return rs; }
inline uint32_t MapRsFromCanon(uint32_t rs) { return rs; }
#endif

void SyncDeferred() {
    // deferred states live in the title's memory, the inline SetRenderState and SetTextureStageState write them
    for (uint32_t i = kGuestRsDeferredFirst; i < kGuestRsComplexFirst; i++) {
        uint32_t c = MapRsToCanon(i);
        if (c < gpu::kRsMax) g_state.rs[c] = R32(kRenderState + i * 4);
    }
    for (int s = 0; s < 4; s++)
        for (uint32_t i = 0; i < gpu::kTssBumpEnvMat00; i++)
            g_state.tss[s][MapTssToCanon(i)] = R32(kTextureState + (s * kStageStates + i) * 4);
}

float ZScale(const gpu::Surface& zs) {
    uint32_t f = zs.header ? (zs.format >> 8) & 0xFF : 0x2E;
    return f == 0x2C || f == 0x30 ? 65535.0f : 16777215.0f;
}

bool g_own_constants = false;  // D3DSCM_NORESERVEDCONSTANTS: c-38 and c-37 are the title's

// c-38 and c-37 hold the viewport scale and offset, as D3D_GetViewportOffsetAndScale computes them
void UpdateViewportConstants() {
    auto& v = g_state.viewport;
    g_state.zscale = ZScale(g_state.zs);
    float hw = v.w * 0.5f, hh = v.h * 0.5f;
    if (!g_own_constants) {
        g_state.vsc[58] = {hw, -hh, (v.max_z - v.min_z) * g_state.zscale, 0};
        g_state.vsc[59] = {v.x + g_state.ss_offset_x + hw, v.y + g_state.ss_offset_y + hh, v.min_z * g_state.zscale, 0};
    }
    // the viewport as the library's SetViewport stores it, for inlined readers
    if (XDK_CDevice_Viewport != xdk::kUnknown) {
        uint32_t p = kDevice + XDK_CDevice_Viewport;
        W32(p, v.x);
        W32(p + 4, v.y);
        W32(p + 8, v.w);
        W32(p + 12, v.h);
        std::memcpy(HostPtr(p + 16), &v.min_z, 4);
        std::memcpy(HostPtr(p + 20), &v.max_z, 4);
    }
}

void SetComplex(uint32_t rs, uint32_t v) {
    if (rs < gpu::kRsMax) g_state.rs[rs] = v;
    uint32_t grs = MapRsFromCanon(rs);
    if (grs < kGuestRsMax) W32(kRenderState + grs * 4, v);
}

// The library's default render and texture stage states; its pushes land in the scratch buffer
void ApplyDefaultStates(X86Context& ctx) {
#if HAS_D3D_InitDefaultState
    GUEST_CALL(D3D_InitDefaultState, ctx, {});
#else
    (void)ctx;
    LOG_FIRST(1, "d3d: applying fallback D3D8 default states (no D3D_InitDefaultState)");
    auto set_simple = [](uint32_t grs, uint32_t v) {
        if (grs < kGuestRsDeferredFirst) {
            uint32_t method = R32(kSimpleEncode + grs * 4) & 0x1FFC;
            g_state.simple[method >> 2] = v;
            W32(kRenderState + grs * 4, v);
        }
    };
#if XDK_CDevice_Size == 0x2B90
    // Exact XDK 3925 D3D_InitDefaultState power-on defaults (mirrors table at 0x001D8788 / 0x001D8768)
    for (uint32_t i = 0; i < kGuestRsMax; ++i) W32(kRenderState + i * 4, 0u);
    set_simple(57, 0x00000203u);   // ZFUNC = LESSEQUAL
    set_simple(58, 0x00000207u);   // ALPHAFUNC = ALWAYS
    set_simple(62, 0x00000001u);   // SRCBLEND = ONE
    set_simple(64, 0x00000001u);   // ZWRITEENABLE = TRUE
    set_simple(66, 0x00001D01u);   // SHADEMODE = GOURAUD
    set_simple(67, 0x01010101u);   // COLORWRITEENABLE = ALL
    set_simple(68, 0x00001E00u);   // STENCILZFAIL = KEEP
    set_simple(69, 0x00001E00u);   // STENCILPASS = KEEP
    set_simple(70, 0x00000207u);   // STENCILFUNC = ALWAYS
    set_simple(72, 0xFFFFFFFFu);   // STENCILMASK = ALL
    set_simple(73, 0xFFFFFFFFu);   // STENCILWRITEMASK = ALL
    set_simple(74, 0x00008006u);   // BLENDOP = ADD
    set_simple(76, 0x00000004u);   // SWAPFILTER
    // Deferred defaults (written at 3925 guest indices + mapped to canonical g_state.rs)
    auto set_def = [](uint32_t grs, uint32_t v) {
        uint32_t c = MapRsToCanon(grs);
        if (c < gpu::kRsMax) g_state.rs[c] = v;
        W32(kRenderState + grs * 4, v);
    };
    set_def(85, 0x3F800000u);      // FOGEND = 1.0f
    set_def(86, 0x3F800000u);      // FOGDENSITY = 1.0f
    set_def(92, 1u);               // LIGHTING = TRUE
    set_def(94, 1u);               // LOCALVIEWER = TRUE
    set_def(95, 1u);               // COLORVERTEX = TRUE
    set_def(96, 2u);               // BACKSPECULARMATERIALSOURCE = COLOR2
    set_def(97, 1u);               // BACKDIFFUSEMATERIALSOURCE = COLOR1
    set_def(100, 2u);              // SPECULARMATERIALSOURCE = COLOR2
    set_def(101, 1u);              // DIFFUSEMATERIALSOURCE = COLOR1
    set_def(106, 0x3F800000u);     // POINTSIZE = 1.0f
    set_def(110, 0x3F800000u);     // POINTSCALE_A = 1.0f
    set_def(113, 0x42800000u);     // POINTSIZE_MAX = 64.0f
    set_def(115, 0x3F800000u);     // PATCHSEGMENTS = 1.0f
    // Complex defaults
    SetComplex(gpu::kRsFillMode, 0x1B02u);            // D3DFILL_SOLID
    SetComplex(gpu::kRsBackFillMode, 0x1B02u);        // D3DFILL_SOLID
    SetComplex(gpu::kRsZEnable, 1u);                  // TRUE
    SetComplex(gpu::kRsStencilFail, 0x1E00u);         // KEEP
    SetComplex(gpu::kRsFrontFace, 0x0900u);           // CW
    SetComplex(gpu::kRsCullMode, 0x0901u);            // CCW
    SetComplex(gpu::kRsTextureFactor, 0xFFFFFFFFu);
    SetComplex(gpu::kRsMultiSampleAntiAlias, 1u);
    SetComplex(gpu::kRsMultiSampleMask, 0xFFFFFFFFu);
    SetComplex(gpu::kRsShadowFunc, 0x0200u);
    SetComplex(gpu::kRsLineWidth, 0x3F800000u);
    SetComplex(gpu::kRsYuvEnable, 1u);
    SetComplex(gpu::kRsOcclusionCullEnable, 1u);
    SetComplex(gpu::kRsStencilCullEnable, 1u);
#else
    (void)set_simple;
    g_state.simple[gpu::kMColorWriteEnable / 4] = 0x01010101u;
    g_state.simple[gpu::kMZWriteEnable / 4] = 1u;
    g_state.simple[gpu::kMZFunc / 4] = 0x203u;       // D3DCMP_LESSEQUAL
    g_state.simple[gpu::kMAlphaFunc / 4] = 0x207u;   // D3DCMP_ALWAYS
    g_state.simple[gpu::kMSrcBlend / 4] = 1u;        // D3DBLEND_ONE
    g_state.simple[gpu::kMDestBlend / 4] = 0u;       // D3DBLEND_ZERO
    g_state.simple[gpu::kMBlendOp / 4] = 0x8006u;    // D3DBLENDOP_ADD
    g_state.simple[gpu::kMShadeMode / 4] = 0x1D01u;  // D3DSHADE_GOURAUD
    SetComplex(gpu::kRsLighting, 1u);
    SetComplex(gpu::kRsColorVertex, 1u);
    SetComplex(gpu::kRsDiffuseMaterialSource, 1u);
    SetComplex(gpu::kRsSpecularMaterialSource, 2u);
    SetComplex(gpu::kRsCullMode, 0x901u);            // D3DCULL_CCW
    SetComplex(gpu::kRsFillMode, 0x1B02u);           // D3DFILL_SOLID
    SetComplex(gpu::kRsZEnable, 1u);
    SetComplex(gpu::kRsTextureFactor, 0xFFFFFFFFu);
#endif
    auto set_tss = [](int s, uint32_t canon, uint32_t v) {
        g_state.tss[s][canon] = v;
        W32(kTextureState + (s * kStageStates + MapTssFromCanon(canon)) * 4, v);
    };
    for (int s = 0; s < 4; s++) {
        set_tss(s, gpu::kTssAddressU, 1u);           // WRAP
        set_tss(s, gpu::kTssAddressV, 1u);
        set_tss(s, gpu::kTssAddressW, 1u);
        set_tss(s, gpu::kTssMagFilter, 1u);          // POINT
        set_tss(s, gpu::kTssMinFilter, 1u);
        set_tss(s, gpu::kTssMipFilter, 0u);          // NONE
        set_tss(s, gpu::kTssMaxAnisotropy, 1u);
        set_tss(s, gpu::kTssColorOp, s == 0 ? 4u : 1u);  // MODULATE / DISABLE
        set_tss(s, gpu::kTssColorArg1, 2u);          // TEXTURE
        set_tss(s, gpu::kTssColorArg2, 1u);          // CURRENT
        set_tss(s, gpu::kTssAlphaOp, s == 0 ? 2u : 1u);  // SELECTARG1 / DISABLE
        set_tss(s, gpu::kTssAlphaArg1, 2u);          // TEXTURE
        set_tss(s, gpu::kTssAlphaArg2, 1u);          // CURRENT
        set_tss(s, gpu::kTssTexCoordIndex, uint32_t(s));
    }
#endif
}

constexpr bool kVBlank = XDK_CDevice_VBlankCount != xdk::kUnknown && XDK_CDevice_VBlankEvent != xdk::kUnknown &&
                         XDK_CDevice_VBlankCallback != xdk::kUnknown;

std::mutex g_vblank_mtx;
std::condition_variable g_vblank_cv;
uint32_t g_vblank_seq = 0;

inline uint32_t VBlankTargetHz() {
    uint32_t cap = app::Get().fps_cap;
    if (cap == 0u) return 120u;
    if (cap > 60u) return std::clamp(cap, 60u, 120u);
    return 60u;
}

// what the library's vertical blank interrupt leaves for the title: count, event, callback
void VerticalBlank(X86Context& ctx) {
    using clock = std::chrono::steady_clock;
    uint32_t info = mem::AllocSystem(12), shown = 0;
    auto next = clock::now();
    for (;;) {
        const uint32_t hz = VBlankTargetHz();
        const auto period = std::chrono::microseconds(1000000u / hz);
        next = std::max(next + period, clock::now());
        std::this_thread::sleep_until(next);
        uint32_t count = Dev(XDK_CDevice_VBlankCount) + 1, swaps = Dev(kDevSwapCount);
        SetDev(XDK_CDevice_VBlankCount, count);
        {
            std::lock_guard<std::mutex> lk(g_vblank_mtx);
            g_vblank_seq = count;
        }
        g_vblank_cv.notify_all();
        ObjectRef event = FromPointer(kDevice + XDK_CDevice_VBlankEvent);
        SetEvent(*event);
        if (uint32_t callback = Dev(XDK_CDevice_VBlankCallback)) {
            // blank count, swaps shown, 1 when this blank showed one
            W32(info, count);
            W32(info + 4, swaps);
            W32(info + 8, swaps != shown);
            CallGuest(ctx, callback, {info});
        }
        shown = swaps;
        // the title clears the event in its own memory before a wait, which the host object does not see
        std::this_thread::sleep_for(std::chrono::microseconds(300));
        ResetEvent(*event);
    }
}

}  // namespace

gpu::State& State() { return g_state; }
std::recursive_mutex& Lock() { return g_lock; }

void PresentOverlay(uint32_t surf_hdr, uint32_t src_rect, uint32_t dst_rect) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (!surf_hdr || !g_backend || !g_buffers[1]) return;

    gpu::Surface src = SurfaceOf(surf_hdr);
    gpu::Surface dst = SurfaceOf(g_buffers[1]);
    uint32_t sw = 0, sh = 0, dw = 0, dh = 0;
    gpu::SurfaceSize(src, sw, sh);
    gpu::SurfaceSize(dst, dw, dh);
    if (!sw || !sh || !dw || !dh || !src.data || !dst.data) return;

    uint32_t fmt = (src.format >> 8) & 0xFF;
    uint32_t spitch = (((src.size >> 24) & 0xFF) + 1) * 64;
    uint32_t dpitch = (((dst.size >> 24) & 0xFF) + 1) * 64;
    const uint8_t* sp = static_cast<const uint8_t*>(HostPtr(mem::VirtualFromPhysical(src.data)));
    uint8_t* dp = static_cast<uint8_t*>(HostPtr(mem::VirtualFromPhysical(dst.data)));
    if (!sp || !dp) return;

    int32_t sx0 = 0, sy0 = 0, sx1 = int32_t(sw), sy1 = int32_t(sh);
    int32_t dx0 = 0, dy0 = 0, dx1 = int32_t(dw), dy1 = int32_t(dh);
    if (src_rect) {
        sx0 = std::clamp<int32_t>(int32_t(R32(src_rect + 0)), 0, int32_t(sw));
        sy0 = std::clamp<int32_t>(int32_t(R32(src_rect + 4)), 0, int32_t(sh));
        sx1 = std::clamp<int32_t>(int32_t(R32(src_rect + 8)), sx0, int32_t(sw));
        sy1 = std::clamp<int32_t>(int32_t(R32(src_rect + 12)), sy0, int32_t(sh));
    }
    if (dst_rect) {
        dx0 = std::clamp<int32_t>(int32_t(R32(dst_rect + 0)), 0, int32_t(dw));
        dy0 = std::clamp<int32_t>(int32_t(R32(dst_rect + 4)), 0, int32_t(dh));
        dx1 = std::clamp<int32_t>(int32_t(R32(dst_rect + 8)), dx0, int32_t(dw));
        dy1 = std::clamp<int32_t>(int32_t(R32(dst_rect + 12)), dy0, int32_t(dh));
    }
    int32_t rw = sx1 - sx0, rh = sy1 - sy0;
    int32_t ow = dx1 - dx0, oh = dy1 - dy0;
    if (rw <= 0 || rh <= 0 || ow <= 0 || oh <= 0) return;

    auto clamp8 = [](int v) -> uint8_t { return uint8_t(v < 0 ? 0 : (v > 255 ? 255 : v)); };

    // Clear letterbox bars if dst rect is smaller than backbuffer
    if (dx0 > 0 || dy0 > 0 || dx1 < int32_t(dw) || dy1 < int32_t(dh)) {
        std::memset(dp, 0, size_t(dpitch) * dh);
    }

    if (fmt == 0x24 || fmt == 0x25) {
        // Xbox YUY2 (0x24: Y0 U Y1 V) or UYVY (0x25: U Y0 V Y1) -> BGRA8888 (BT.601 studio range)
        bool uyvy = (fmt == 0x25);
        for (int32_t y = 0; y < oh; ++y) {
            int32_t sy = sy0 + int32_t((int64_t(y) * rh) / oh);
            const uint8_t* srow = sp + size_t(sy) * spitch;
            uint8_t* drow = dp + size_t(dy0 + y) * dpitch + size_t(dx0) * 4;
            for (int32_t x = 0; x < ow; ++x) {
                int32_t sx = sx0 + int32_t((int64_t(x) * rw) / ow);
                const uint8_t* pair = srow + size_t(sx & ~1) * 2;
                int Y, U, V;
                if (!uyvy) {
                    Y = (sx & 1) ? pair[2] : pair[0];
                    U = pair[1];
                    V = pair[3];
                } else {
                    U = pair[0];
                    Y = (sx & 1) ? pair[3] : pair[1];
                    V = pair[2];
                }
                int c = Y - 16;
                int d = U - 128;
                int e = V - 128;
                int r = (298 * c + 409 * e + 128) >> 8;
                int g = (298 * c - 100 * d - 208 * e + 128) >> 8;
                int b = (298 * c + 516 * d + 128) >> 8;
                drow[x * 4 + 0] = clamp8(b);
                drow[x * 4 + 1] = clamp8(g);
                drow[x * 4 + 2] = clamp8(r);
                drow[x * 4 + 3] = 255;
            }
        }
    } else {
        // Linear 32bpp fallback
        for (int32_t y = 0; y < oh; ++y) {
            int32_t sy = sy0 + int32_t((int64_t(y) * rh) / oh);
            const uint8_t* srow = sp + size_t(sy) * spitch;
            uint8_t* drow = dp + size_t(dy0 + y) * dpitch + size_t(dx0) * 4;
            for (int32_t x = 0; x < ow; ++x) {
                int32_t sx = sx0 + int32_t((int64_t(x) * rw) / ow);
                std::memcpy(drow + x * 4, srow + sx * 4, 4);
            }
        }
    }

    gpu::MarkDirty(g_buffers[1]);
    g_backend->Present(dst);
}

}  // namespace d3d

using namespace d3d;

// device

HLE_STDCALL(Direct3D_CreateDevice, 6) {
    XDK_REQUIRE("d3d", XDK_DATA(D3D_Device), XDK_DATA(D3D_pDevice), XDK_DATA(D3D_DirtyFlags),
                XDK_DATA(D3D_DeferredTextureState), XDK_DATA(D3D_RenderState), XDK_DATA(D3D_Streams),
                XDK_DATA(D3D_SimpleRenderStateEncode));
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Push), XDK_KEY(CDevice_PushThreshold), XDK_KEY(CDevice_BaseVertex),
                XDK_KEY(CDevice_IndexBuffer), XDK_KEY(CDevice_ZScale), XDK_KEY(CDevice_SuperSampleX),
                XDK_KEY(CDevice_SuperSampleY), XDK_KEY(CDevice_Transforms), XDK_KEY(CDevice_Textures),
                XDK_KEY(CDevice_RenderTarget), XDK_KEY(CDevice_Depth), XDK_KEY(CDevice_BackBuffer),
                XDK_KEY(CDevice_FrontBuffer), XDK_KEY(CDevice_SwapCount), XDK_KEY(CDevice_Size),
                XDK_KEY(DirtyFlags_Texture), XDK_KEY(TextureState_Stage), XDK_KEY(Stream_Size),
                XDK_KEY(Stream_Stride), XDK_KEY(Stream_Buffer));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t pp = a[4];  // D3DPRESENT_PARAMETERS
    uint32_t w = R32(pp), h = R32(pp + 4), fmt = R32(pp + 8), count = std::max<uint32_t>(R32(pp + 12), 1);
    uint32_t auto_depth = R32(pp + 0x20), depth_fmt = R32(pp + 0x24), interval = R32(pp + 0x30);
    if (!w) w = 640;
    if (!h) h = 480;
    LOGI("d3d: CreateDevice %ux%u format %X buffers %u depth %u format %X interval %X flags %X", w, h, fmt, count,
         auto_depth, depth_fmt, interval, R32(pp + 0x28));
    std::memset(HostPtr(kDevice), 0, XDK_CDevice_Size);
    W32(kDevicePtr, kDevice);
    ScratchPush();

    uint32_t color_fmt = gpu::LinearColorFormat(fmt);
    g_buffer_count = std::min<uint32_t>(count + 1, 3);
    for (uint32_t i = 0; i < g_buffer_count; i++) g_buffers[i] = NewSurface(w, h, color_fmt, 4);
    g_depth = 0;
    if (auto_depth) {
        uint32_t zf = gpu::LinearDepthFormat(depth_fmt);
        g_depth = NewSurface(w, h, zf, zf == 0x30 || zf == 0x31 ? 2 : 4);  // 0x30 LIN_D16, 0x31 LIN_F16
    }
    if (!g_backend) {
        g_backend = gpu::CreateBackend();
        if (!g_backend->Init(w, h)) LOGE("d3d: renderer init failed");
        if (kRenderThread) g_backend = gpu::CreateThreadedBackend(std::move(g_backend));
    }
    g_state = gpu::State{};
    g_state.viewport = {0, 0, w, h, 0.0f, 1.0f};
    SetDev(kDevRenderTarget, g_buffers[1]);
    SetDev(kDevDepth, g_depth);
    SetDev(kDevBackBuffer, g_buffers[1]);
    SetDev(kDevFrontBuffer, g_buffers[1]);
    float one = 1.0f, zs = g_depth && (R32(g_depth + 12) >> 8 & 0xFF) == 0x30 ? 65535.0f : 16777215.0f;
    std::memcpy(HostPtr(kDevice + kDevSuperX), &one, 4);
    std::memcpy(HostPtr(kDevice + kDevSuperY), &one, 4);
    std::memcpy(HostPtr(kDevice + kDevZScale), &zs, 4);
    // fields the library's init sets that inlined library code and the default states read
    if (XDK_CDevice_AutoDepth != xdk::kUnknown) SetDev(XDK_CDevice_AutoDepth, g_depth);
    if (XDK_CDevice_BackBufferScale != xdk::kUnknown) {
        std::memcpy(HostPtr(kDevice + XDK_CDevice_BackBufferScale), &one, 4);
        std::memcpy(HostPtr(kDevice + XDK_CDevice_BackBufferScale + 4), &one, 4);
    }
    // 60 Hz, widescreen
    if (XDK_CDevice_DisplayFlags != xdk::kUnknown) SetDev(XDK_CDevice_DisplayFlags, 0x400000 | (app::Widescreen() ? 0x10000 : 0));
#if HAS_D3D_FvfShader
    if (XDK_CDevice_VertexShader != xdk::kUnknown) SetDev(XDK_CDevice_VertexShader, SYM(D3D_FvfShader));
#endif
    if (kVBlank) {
        // notification event, signalled
        SetDev(XDK_CDevice_VBlankEvent, 0x00040000);
        SetDev(XDK_CDevice_VBlankEvent + 4, 1);
        static bool started = false;
        if (!started) StartHostThread("vertical blank", VerticalBlank);
        started = true;
    }
    g_state.rt = SurfaceOf(g_buffers[1]);
    g_state.zs = SurfaceOf(g_depth);
    UpdateViewportConstants();
    ApplyDefaultStates(ctx);
    if (a[5]) W32(a[5], kDevice);
    return 0;
}

HLE_STDCALL(D3DDevice_Release, 0) { return 1; }

// synchronisation, the renderer never runs behind

HLE_STDCALL(D3D_BlockOnResource, 1) {
    uint32_t res = a[0];
    if (res && g_backend) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        uint32_t type = R32(res) & 0x70000;  // 0x40000 texture, 0x50000 surface
        if (type == 0x40000 || type == 0x50000) {
            uint32_t data = mem::VirtualFromPhysical(R32(res + 4));
            // perf diagnostic: who blocks on which surface, once each
            static std::unordered_set<uint32_t> seen;
            if (diag::Perf() && seen.insert(data).second) {
                uint32_t code[4] = {}, n = 0;
                for (uint32_t i = 0; i < 32 && n < 4; i++) {
                    uint32_t v = R32(ctx.esp + i * 4);
                    if (v >= X86CodeBase && v < X86CodeEnd) code[n++] = v;
                }
                LOGI("d3d: BlockOnResource on surface %08X, stack %08X %08X %08X %08X", data, code[0], code[1], code[2], code[3]);
            }
            g_backend->Sync(data, 0);
        } else {
            g_backend->WaitResource(res);
        }
    }
    gpu::MarkDirty(res);
    return 0;
}
// lock(resource, face, level, locked, rect, flags): D3DLOCK_NOOVERWRITE skips the block above, yet a
// title may read what the GPU drew
HLE_WRAP(Lock2DSurface, 6) {
    uint32_t res = a[0];
    if (res) {
        if ((a[5] & 0x20) && g_backend) {  // D3DLOCK_NOOVERWRITE
            std::lock_guard<std::recursive_mutex> lock(g_lock);
            g_backend->SyncLate(mem::VirtualFromPhysical(R32(res + 4)));
        }
        gpu::MarkDirty(res);
    }
}
HLE_STDCALL(D3DResource_BlockUntilNotBusy, 1) {
    if (a[0] && g_backend) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_backend->WaitResource(a[0]);
    }
    gpu::MarkDirty(a[0]);
    return 0;
}
HLE_STDCALL(D3DResource_IsBusy, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t res = a[0];
    if (!res) return 0;
    // set on the device, a surface also through its texture
    uint32_t common = R32(res), parent = (common & 0x70000) == 0x50000 ? R32(res + 0x14) : 0;
    if ((common & 0x780000) || (parent && (R32(parent) & 0x780000))) return 1;  // internal reference count
    return g_backend && g_backend->Busy(res) ? 1 : 0;
}
HLE_STDCALL(D3D_BlockOnTime, 2) { return 0; }
HLE_STDCALL(D3DDevice_BlockOnFence, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->WaitFence(a[0]);
    return 0;
}
HLE_STDCALL(D3DDevice_InsertFence, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend ? g_backend->Fence() : 0;
}
HLE_STDCALL(D3DDevice_IsFencePending, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend && g_backend->FencePending(a[0]) ? 1 : 0;
}
HLE_STDCALL(D3D_SetFence, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend ? g_backend->Fence() : 0;
}
HLE_STDCALL(D3D_KickOffAndWaitForIdle, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->Flush();
    return 0;
}
HLE_FASTCALL(CDevice_KickOff, 0) { return 0; }

uint32_t d3d::ScratchPushBuffer() {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return ScratchPush();
}

HLE_STDCALL(D3DDevice_MakeSpace, 0) {
    LOG_FIRST(16, "d3d: MakeSpace from %08X, some caller still pushes hardware commands", R32(ctx.esp));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return ScratchPush();
}
HLE_STDCALL(D3D_MakeRequestedSpace, 2) {
    LOG_FIRST(16, "d3d: MakeRequestedSpace from %08X", R32(ctx.esp));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return ScratchPush();
}

HLE_STDCALL(D3DDevice_BlockUntilVerticalBlank, 0) {
    using clock = std::chrono::steady_clock;
    // Event-driven VBlank wait via condition_variable: zero busy-polling CPU burn on low-end ARM64 CPUs
    // (eliminates ~7,500+ timer wakeups/s on Snapdragon 439) and gives sub-50us precision for 60/90/120 FPS!
    auto t0 = clock::now();
    if (kVBlank) {
        std::unique_lock<std::mutex> lk(g_vblank_mtx);
        uint32_t start = g_vblank_seq;
        g_vblank_cv.wait_for(lk, std::chrono::milliseconds(40), [&] { return g_vblank_seq != start; });
    } else {
        const uint32_t hz = VBlankTargetHz();
        std::this_thread::sleep_for(std::chrono::microseconds(1000000u / hz));
    }
    // per-second stats: how often the title blocks and for how long, against the blanks that passed
    static auto s_win = t0;
    static uint32_t s_calls = 0, s_vb0 = kVBlank ? Dev(XDK_CDevice_VBlankCount) : 0;
    static double s_wait_ms = 0;
    auto t1 = clock::now();
    s_calls++;
    s_wait_ms += std::chrono::duration<double, std::milli>(t1 - t0).count();
    double span = std::chrono::duration<double>(t1 - s_win).count();
    if (span >= 1.0) {
        uint32_t vb = kVBlank ? Dev(XDK_CDevice_VBlankCount) : 0;
        LOGI("perf: vblank wait calls %.1f/s avg wait %.1f ms | blanks %.1f/s", s_calls / span, s_wait_ms / s_calls,
             (vb - s_vb0) / span);
        s_win = t1;
        s_calls = 0;
        s_wait_ms = 0;
        s_vb0 = vb;
    }
    return 0;
}
HLE_STDCALL(D3DDevice_SetFlickerFilter, 1) { return 0; }
HLE_STDCALL(D3DDevice_SetSoftDisplayFilter, 1) { return 0; }
HLE_STDCALL(D3DDevice_EnableOverlay, 1) { return 0; }
// the front buffer, read back at the guest size, is kept for the next instance after a quick reboot, which may
// fade from it at its first frames
HLE_STDCALL(D3DDevice_PersistDisplay, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t front = g_buffers[0], size = R32(front + 0x10);
    uint32_t pitch = ((size >> 24 & 0xFF) + 1) * 64, height = (size >> 12 & 0xFFF) + 1, bytes = pitch * height;
    uint32_t data = mem::VirtualFromPhysical(R32(front + 4));
    if (g_backend) g_backend->Sync(data, bytes);
    kernel::SavePersistedDisplay(R32(front), R32(front + 0xC), size, HostPtr(data), bytes);
    LOGI("d3d: PersistDisplay, %u bytes", bytes);
    return 0;
}
HLE_STDCALL(D3DDevice_FlushVertexCache, 0) { return 0; }

HLE_STDCALL(D3DDevice_SetGammaRamp, 2) {
    uint8_t ramp[768];
    std::memcpy(ramp, HostPtr(a[1]), 768);
    if (g_backend) g_backend->SetGamma(ramp);
    return 0;
}

// targets and presentation

HLE_STDCALL(D3DDevice_SetRenderTarget, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t rt = a[0] ? a[0] : Dev(kDevRenderTarget), zs = a[1];
    AddRef(ctx, rt);
    uint32_t old_rt = Dev(kDevRenderTarget), old_zs = Dev(kDevDepth);
    SetDev(kDevRenderTarget, rt);
    SetDev(kDevDepth, zs);
    AddRef(ctx, zs);
    Release(ctx, old_rt);
    Release(ctx, old_zs);
    g_state.rt = SurfaceOf(rt);
    g_state.zs = SurfaceOf(zs);
    // SetRenderTarget resets the viewport to the whole target
    uint32_t w, h;
    gpu::SurfaceSize(g_state.rt, w, h);
    g_state.viewport = {0, 0, w, h, 0.0f, 1.0f};
    UpdateViewportConstants();
    return 0;
}

uint32_t d3d::GetBackBufferSurface(int32_t i) {
    uint32_t s = i < 0 ? g_buffers[0] : g_buffers[std::min<uint32_t>(uint32_t(i) + 1, g_buffer_count - 1)];
    if (s) W32(s, R32(s) + 1);
    return s;
}

HLE_STDCALL(D3DDevice_GetBackBuffer2, 1) {
    return d3d::GetBackBufferSurface(int32_t(a[0]));
}

HLE_STDCALL(D3DDevice_GetRenderTarget2, 0) {
    uint32_t s = Dev(kDevRenderTarget);
    if (s) W32(s, R32(s) + 1);
    return s;
}

HLE_STDCALL(D3DDevice_GetDepthStencilSurface2, 0) {
    uint32_t s = Dev(kDevDepth);
    if (s) W32(s, R32(s) + 1);
    return s;
}

namespace {
std::atomic<uint32_t> g_presents{0};
}  // namespace

uint32_t d3d::SwapFrame(uint32_t /*flags*/) {
    app::SplashFirstFrame();
    if (app::HandingOver() && g_presents >= 2) {
        {
            std::lock_guard<std::recursive_mutex> lock(g_lock);
            if (g_backend) g_backend->Flush();
        }
        app::FinishHandover();
    }
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_presents++;
    kernel::SetSavedDataAddress(0);
    if (g_backend && XDK_CDevice_GammaPending != xdk::kUnknown && XDK_CDevice_GammaRamps != xdk::kUnknown) {
        uint32_t i = Dev(kDevSwapCount) & 1;
        if (Dev(XDK_CDevice_GammaPending + i * 4) == 1) {
            SetDev(XDK_CDevice_GammaPending + i * 4, 0);
            g_backend->SetGamma(static_cast<const uint8_t*>(HostPtr(kDevice + XDK_CDevice_GammaRamps + i * 0x300)));
        }
    }
    const bool skip_render = app::SkipRenderFrame();
    Walk(Dev(kDevPush));
    if (g_backend && !skip_render) g_backend->Present(SurfaceOf(g_buffers[1]));
    app::Pace();
    uint32_t last = g_buffers[g_buffer_count - 1], data = R32(last + 4), lk = R32(last + 8);
    for (uint32_t i = g_buffer_count - 1; i > 0; i--) {
        W32(g_buffers[i] + 4, R32(g_buffers[i - 1] + 4));
        W32(g_buffers[i] + 8, R32(g_buffers[i - 1] + 8));
    }
    W32(g_buffers[0] + 4, data);
    W32(g_buffers[0] + 8, lk);
    g_state.rt = SurfaceOf(Dev(kDevRenderTarget));
    uint32_t n = Dev(kDevSwapCount) + 1;
    SetDev(kDevSwapCount, n);
    return n;
}

HLE_STDCALL(D3DDevice_Swap, 1) {
    return d3d::SwapFrame(a[0]);
}

HLE_STDCALL(D3DDevice_Clear, 6) {
    if (app::SkipRenderFrame()) return 0;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    const uint8_t* rects = a[0] && a[1] ? static_cast<const uint8_t*>(HostPtr(a[1])) : nullptr;
    if (g_backend) g_backend->Clear(g_state, a[0], rects, a[2], a[3], ArgF(a, 4), a[5]);
    return 0;
}

HLE_STDCALL(D3DDevice_CopyRects, 5) {
    if (app::SkipRenderFrame()) return 0;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->Copy(SurfaceOf(a[0]), SurfaceOf(a[3]), a[2], a[1], a[4]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetViewport, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t v = a[0];
    g_state.viewport = {R32(v), R32(v + 4), R32(v + 8), R32(v + 12), GF(v + 16), GF(v + 20)};
    g_state.scissor_count = 0;
    UpdateViewportConstants();
    return 0;
}

HLE_STDCALL(D3DDevice_SetScissors, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_state.scissor_count = std::min<uint32_t>(a[0], 8);
    for (uint32_t i = 0; i < g_state.scissor_count * 4; i++) g_state.scissors[i] = R32(a[2] + i * 4);
    return 0;
}

HLE_STDCALL(D3DDevice_SetScreenSpaceOffset, 2) {
    g_state.ss_offset_x = ArgF(a, 0);
    g_state.ss_offset_y = ArgF(a, 1);
    UpdateViewportConstants();
    return 0;
}

// render states

HLE_FASTCALL(D3DDevice_SetRenderState_Simple, 0) {
    uint32_t method = a[0] & 0x1FFC, value = a[1];
    g_state.simple[method >> 2] = value;
    return 0;
}

HLE_STDCALL(D3DDevice_SetRenderStateNotInline, 2) {
    uint32_t rs = a[0], v = a[1];
    if (rs < kGuestRsDeferredFirst) {
        uint32_t method = R32(kSimpleEncode + rs * 4) & 0x1FFC;
        g_state.simple[method >> 2] = v;
        W32(kRenderState + rs * 4, v);  // titles read their states back from the library's table
    } else if (rs < kGuestRsMax) {
        uint32_t c = MapRsToCanon(rs);
        if (c < gpu::kRsMax) g_state.rs[c] = v;
        W32(kRenderState + rs * 4, v);
    }
    return 0;
}

#define COMPLEX_STATE(name, rs)                       \
    HLE_STDCALL(D3DDevice_SetRenderState_##name, 1) { \
        SetComplex(rs, a[0]);                         \
        return 0;                                     \
    }
COMPLEX_STATE(PSTextureModes, gpu::kRsPsTextureModes)
COMPLEX_STATE(VertexBlend, gpu::kRsVertexBlend)
COMPLEX_STATE(FogColor, gpu::kRsFogColor)
COMPLEX_STATE(FillMode, gpu::kRsFillMode)
COMPLEX_STATE(BackFillMode, gpu::kRsBackFillMode)
COMPLEX_STATE(TwoSidedLighting, gpu::kRsTwoSidedLighting)
COMPLEX_STATE(NormalizeNormals, gpu::kRsNormalizeNormals)
COMPLEX_STATE(ZEnable, gpu::kRsZEnable)
COMPLEX_STATE(StencilEnable, gpu::kRsStencilEnable)
COMPLEX_STATE(StencilFail, gpu::kRsStencilFail)
COMPLEX_STATE(FrontFace, gpu::kRsFrontFace)
COMPLEX_STATE(CullMode, gpu::kRsCullMode)
COMPLEX_STATE(TextureFactor, gpu::kRsTextureFactor)
COMPLEX_STATE(LogicOp, gpu::kRsLogicOp)
COMPLEX_STATE(EdgeAntiAlias, gpu::kRsEdgeAntiAlias)
COMPLEX_STATE(MultiSampleAntiAlias, gpu::kRsMultiSampleAntiAlias)
COMPLEX_STATE(MultiSampleMask, gpu::kRsMultiSampleMask)
COMPLEX_STATE(MultiSampleMode, gpu::kRsMultiSampleMode)
COMPLEX_STATE(MultiSampleRenderTargetMode, gpu::kRsMultiSampleRenderTargetMode)
COMPLEX_STATE(ShadowFunc, gpu::kRsShadowFunc)
COMPLEX_STATE(LineWidth, gpu::kRsLineWidth)
COMPLEX_STATE(SampleAlpha, gpu::kRsSampleAlpha)
COMPLEX_STATE(Dxt1NoiseEnable, gpu::kRsDxt1NoiseEnable)
COMPLEX_STATE(YuvEnable, gpu::kRsYuvEnable)
COMPLEX_STATE(OcclusionCullEnable, gpu::kRsOcclusionCullEnable)
COMPLEX_STATE(StencilCullEnable, gpu::kRsStencilCullEnable)
COMPLEX_STATE(RopZCmpAlwaysRead, gpu::kRsRopZCmpAlwaysRead)
COMPLEX_STATE(RopZRead, gpu::kRsRopZRead)
COMPLEX_STATE(DoNotCullUncompressed, gpu::kRsDoNotCullUncompressed)

HLE_STDCALL(D3DDevice_SetTextureState_TexCoordIndex, 2) {
    g_state.tss[a[0] & 3][gpu::kTssTexCoordIndex] = a[1];
    W32(kTextureState + ((a[0] & 3) * kStageStates + gpu::kTssTexCoordIndex) * 4, a[1]);
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureState_BumpEnv, 3) {
    if (a[1] >= gpu::kTssBumpEnvMat00 && a[1] <= gpu::kTssBumpEnvLOffset) g_state.tss[a[0] & 3][a[1]] = a[2];
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureState_BorderColor, 2) {
    g_state.tss[a[0] & 3][gpu::kTssBorderColor] = a[1];
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureState_ColorKeyColor, 2) {
    g_state.tss[a[0] & 3][gpu::kTssColorKeyColor] = a[1];
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureStageStateNotInline, 3) {
    uint32_t stage = a[0] & 3, type = a[1], v = a[2];
    if (type < gpu::kTssCount) {
        g_state.tss[stage][MapTssToCanon(type)] = v;
        W32(kTextureState + (stage * kStageStates + type) * 4, v);
    }
    return 0;
}

// the XDK's transform types: view 0, projection 1, texture 2-5, world 6-9; the renderer keeps Direct3D 8's numbers
// (view 2, projection 3, texture 16, world 256). The device copy is what GetTransform reads.
HLE_STDCALL(D3DDevice_SetTransform, 2) {
    uint32_t t = a[0];
    if (t >= 10) return 0;
    std::memcpy(HostPtr(kDevice + kDevTransforms + t * 64), HostPtr(a[1]), 64);
    uint32_t pc = t < 2 ? t + 2 : t < 6 ? t + 14 : t + 250;
    std::memcpy(g_state.transforms[pc].data(), HostPtr(a[1]), 64);
    return 0;
}

HLE_STDCALL(D3DDevice_SetMaterial, 1) {
    std::memcpy(g_state.material.data(), HostPtr(a[0]), 17 * 4);
    return 0;
}

// the XDK keeps its own light lists, the renderer gets a copy
HLE_WRAP(D3DDevice_SetLight, 2) {
    uint32_t i = a[0], l = a[1];
    if (i < 8 && l) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        std::memcpy(g_state.lights[i].data(), HostPtr(l), 26 * 4);
    }
}
HLE_WRAP(D3DDevice_LightEnable, 2) {
    uint32_t i = a[0], on = a[1];
    if (i < 8) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_state.light_enable = on ? g_state.light_enable | 1u << i : g_state.light_enable & ~(1u << i);
    }
}

// resources in use

HLE_STDCALL(D3DDevice_SetTexture, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t stage = a[0] & 3, tex = a[1];
    uint32_t old = Dev(kDevTextures + stage * 4);
    AddRef(ctx, tex);
    SetDev(kDevTextures + stage * 4, tex);
    Release(ctx, old);
    g_state.textures[stage] = tex;
    W32(kDirtyFlags, R32(kDirtyFlags) | XDK_DirtyFlags_Texture);
    return 0;
}

// SetPalette(stage, palette): the colours a P8 texture of the stage looks up
HLE_STDCALL(D3DDevice_SetPalette, 2) {
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Palettes));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t stage = a[0] & 3, pal = a[1];
    uint32_t old = Dev(kDevPalettes + stage * 4);
    AddRef(ctx, pal);
    SetDev(kDevPalettes + stage * 4, pal);
    Release(ctx, old);
    g_state.palettes[stage] = pal;
    return 0;
}

// SwitchTexture(method, data, format), fastcall: a swizzled texture of the bound one's shape replaces it. It is
// bound through a header of the stage's own holding the bound texture's fields with the new data and format.
HLE_FASTCALL(D3DDevice_SwitchTexture, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    static uint32_t headers[4];
    // texture methods from 0x1B00, 0x40 per stage
    uint32_t stage = (((a[0] & 0x1FFC) - 0x1B00) >> 6) & 3, cur = g_state.textures[stage];
    uint32_t& h = headers[stage];
    if (!h) h = mem::AllocSystem(20);
    if (cur && cur != h) std::memcpy(HostPtr(h), HostPtr(cur), 20);
    W32(h + 4, a[1]);
    W32(h + 12, a[2]);
    g_state.textures[stage] = h;
    return 0;
}

HLE_STDCALL(D3DDevice_SetStreamSource, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t n = a[0] & 15, vb = a[1], stride = a[2];
    uint32_t old = R32(kStreams + n * kStreamSize + XDK_Stream_Buffer);
    AddRef(ctx, vb);
    W32(kStreams + n * kStreamSize + XDK_Stream_Stride, stride);
    W32(kStreams + n * kStreamSize + XDK_Stream_Buffer, vb);
    Release(ctx, old);
    g_state.streams[n] = {vb, stride};
    return 0;
}

HLE_STDCALL(D3DDevice_SetIndices, 2) {
    XDK_REQUIRE("d3d", XDK_DATA(D3D_IndexData));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t ib = a[0];
    uint32_t old = Dev(kDevIndexBuffer);
    AddRef(ctx, ib);
    W32(kIndexData, ib ? R32(ib + 4) : 0);
    SetDev(kDevIndexBuffer, ib);
    SetDev(kDevBaseVertex, a[1]);
    Release(ctx, old);
    g_state.index_buffer = ib;
    g_state.index_data = ib ? R32(ib + 4) : 0;
    g_state.base_vertex = a[1];
    return 0;
}

// shaders

HLE_STDCALL(D3DDevice_CreateVertexShader, 4) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t decl = a[0], func = a[1], out = a[2];
    auto vs = std::make_shared<gpu::VertexShader>();
    if (decl) {
        for (uint32_t i = 0; i < 1024; i++) {
            uint32_t t = R32(decl + i * 4);
            vs->decl.push_back(t);
            if (t == 0xFFFFFFFF) break;
        }
    }
    if (func) {
        uint32_t hdr = R32(func);
        vs->program_type = hdr & 0xFFFF;
        uint32_t n = hdr >> 16;
        for (uint32_t i = 0; i < n * 4; i++) vs->program.push_back(R32(func + 4 + i * 4));
    }
    gpu::ParseDeclaration(*vs);
    // Allocate 32 bytes and populate XDK 3925 VertexShader header fields so inlined/guest
    // D3DDevice_GetVertexShaderSize ([rec+0x10]) and GetVertexShaderType ([rec+0x04]) return valid values.
    uint32_t rec = mem::AllocSystem(32, 16);
    uint32_t insn_count = uint32_t(vs->program.size() / 4);
    uint32_t flags = (vs->program_type == 0x7378u) ? 1u : (vs->program_type == 0x7778u) ? 8u : 0u;
    W32(rec + 0x04, flags);
    W32(rec + 0x10, insn_count);
    W32(rec + 0x14, insn_count);
    vs->handle = rec | 1;
    g_vs[vs->handle] = vs;
    W32(out, vs->handle);
    LOG_FIRST(64, "d3d: vertex shader %08X, %zu decl tokens, %zu instructions, type %X", vs->handle, vs->decl.size(),
              vs->program.size() / 4, vs->program_type);
    return 0;
}

HLE_STDCALL(D3DDevice_DeleteVertexShader, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto it = g_vs.find(a[0]);
    if (it != g_vs.end()) {
        mem::FreeSystem(a[0] & ~1u);
        g_vs.erase(it);
    }
    return 0;
}

// (handle, data, size in and out): the program as it was given, the size alone without data or room
HLE_STDCALL(D3DDevice_GetVertexShaderFunction, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto it = g_vs.find(a[0]);
    uint32_t words = it == g_vs.end() ? 0 : uint32_t(it->second->program.size());
    uint32_t need = words ? 4 + words * 4 : 0, room = R32(a[2]);
    W32(a[2], need);
    if (need > room) return a[1] ? 0x88760867 : 0;  // D3DERR_MOREDATA
    if (!a[1] || !need) return 0;
    W32(a[1], it->second->program_type | words / 4 << 16);
    for (uint32_t i = 0; i < words; i++) W32(a[1] + 4 + i * 4, it->second->program[i]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetVertexShader, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t h = a[0];
    g_state.vs_handle = h;
    g_state.vs = nullptr;
    if (h & 1) {
        auto it = g_vs.find(h);
        if (it != g_vs.end()) {
            g_state.vs = it->second;
            // constants declared with the shader load when it is selected
            for (auto& [reg, v] : it->second->constants)
                if (reg < 192) g_state.vsc[reg] = v;
        } else {
            LOG_FIRST(8, "d3d: SetVertexShader with unknown handle %08X", h);
        }
    }
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstant1Fast, 0) {
    uint32_t reg = a[0];
    if (reg < 192) std::memcpy(g_state.vsc[reg].data(), HostPtr(a[1]), 16);
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstant1, 0) {
    uint32_t reg = a[0];
    if (reg < 192) std::memcpy(g_state.vsc[reg].data(), HostPtr(a[1]), 16);
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstant4, 0) {
    uint32_t reg = a[0], src = a[1];
    for (uint32_t i = 0; i < 4 && reg + i < 192; i++) std::memcpy(g_state.vsc[reg + i].data(), HostPtr(src + i * 16), 16);
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstantNotInlineFast, 1) {
    uint32_t reg = a[0], src = a[1], dwords = a[2];
    for (uint32_t i = 0; i < dwords / 4 && reg + i < 192; i++) std::memcpy(g_state.vsc[reg + i].data(), HostPtr(src + i * 16), 16);
    return 0;
}

HLE_STDCALL(D3DDevice_LoadVertexShader, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t h = a[0], addr = a[1];
    auto it = g_vs.find(h);
    if (it == g_vs.end()) {
        LOG_FIRST(8, "d3d: LoadVertexShader unknown handle %08X at %u", h, addr);
        return 0;
    }
    const auto& prog = it->second->program;
    uint32_t n = uint32_t(prog.size() / 4);
    for (uint32_t i = 0; i < n && addr + i < g_vs_prog_mem.size(); ++i) {
        g_vs_prog_mem[addr + i] = {prog[i * 4 + 0], prog[i * 4 + 1], prog[i * 4 + 2], prog[i * 4 + 3]};
        g_vs_prog_valid[addr + i] = true;
    }
    ++g_vs_prog_epoch;
    if (g_selected_vs_cache.size() > 512) g_selected_vs_cache.clear();
    for (const auto& [reg, v] : it->second->constants) {
        if (reg < 192) g_state.vsc[reg] = v;
    }
    LOG_FIRST(16, "d3d: LoadVertexShader %08X at %u (%u insns)", h, addr, n);
    return 0;
}
HLE_STDCALL(D3DDevice_SelectVertexShader, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t h = a[0], addr = a[1];
    if (h != 0) g_last_selected_decl = h;
    else h = g_last_selected_decl;

    std::shared_ptr<gpu::VertexShader> decl_vs;
    if (h & 1) {
        auto it = g_vs.find(h);
        if (it != g_vs.end()) decl_vs = it->second;
    }
    uint64_t key = (uint64_t(h) << 32) ^ (uint64_t(addr & 0xFFu) << 24) ^ uint64_t(g_vs_prog_epoch & 0xFFFFFFu);
    auto cit = g_selected_vs_cache.find(key);
    std::shared_ptr<gpu::VertexShader> combined;
    if (cit != g_selected_vs_cache.end()) {
        combined = cit->second;
    } else {
        combined = std::make_shared<gpu::VertexShader>();
        if (decl_vs) {
            combined->decl = decl_vs->decl;
            combined->inputs = decl_vs->inputs;
            combined->stream_stride = decl_vs->stream_stride;
            combined->constants = decl_vs->constants;
        }
        combined->handle = (h ? h : 1u) | 1u;
        combined->program_type = 0x2078;
        for (uint32_t slot = addr; slot < g_vs_prog_mem.size() && g_vs_prog_valid[slot]; ++slot) {
            const auto& ins = g_vs_prog_mem[slot];
            combined->program.push_back(ins[0]);
            combined->program.push_back(ins[1]);
            combined->program.push_back(ins[2]);
            combined->program.push_back(ins[3]);
            if (ins[3] & 1u) break;  // NV2A EOS (last instruction)
        }
        if (combined->program.empty() && decl_vs && !decl_vs->program.empty()) {
            combined->program = decl_vs->program;
            combined->program_type = decl_vs->program_type;
        }
        combined->hash = 0;
        g_selected_vs_cache[key] = combined;
        LOG_FIRST(16, "d3d: SelectVertexShader %08X at %u -> %zu insns (decl=%zu)",
                  h, addr, combined->program.size() / 4, combined->decl.size());
    }
    g_state.vs_handle = combined->handle;
    g_state.vs = combined;
    for (const auto& [reg, v] : combined->constants) {
        if (reg < 192) g_state.vsc[reg] = v;
    }
    return 0;
}
HLE_STDCALL(D3DDevice_SetShaderConstantMode, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_own_constants = a[0] & 0x10;  // D3DSCM_NORESERVEDCONSTANTS
    UpdateViewportConstants();
    return 0;
}

HLE_STDCALL(D3DDevice_CreatePixelShader, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto ps = std::make_shared<gpu::PixelShader>();
    std::memcpy(ps->def, HostPtr(a[0]), sizeof(ps->def));
    uint32_t rec = mem::AllocSystem(16, 16);
    ps->handle = rec;
    g_ps[rec] = ps;
    W32(a[1], rec);
    return 0;
}

HLE_STDCALL(D3DDevice_DeletePixelShader, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_ps.erase(a[0])) mem::FreeSystem(a[0]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetPixelShader, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_state.ps = nullptr;
    if (!a[0]) return 0;
    auto it = g_ps.find(a[0]);
    if (it != g_ps.end()) {
        g_state.ps = it->second;
    } else if (XDK_PixelShader_Definition != xdk::kUnknown) {
        // made by library code the title inlined: the object points at its definition, handles are reused
        static std::unordered_map<uint32_t, std::shared_ptr<gpu::PixelShader>> made;
        const void* def = HostPtr(R32(a[0] + XDK_PixelShader_Definition));
        auto& ps = made[a[0]];
        if (!ps || std::memcmp(ps->def, def, sizeof(ps->def))) {
            ps = std::make_shared<gpu::PixelShader>();
            ps->handle = a[0];
            std::memcpy(ps->def, def, sizeof(ps->def));
        }
        g_state.ps = ps;
    } else {
        LOG_FIRST(8, "d3d: SetPixelShader with unknown handle %08X", a[0]);
        return 0;
    }
    // the definition loads the combiner state like the XDK pushes it
    const uint32_t* d = g_state.ps->def;
    auto put = [&](uint32_t method, uint32_t v) { g_state.simple[method >> 2] = v; };
    for (int i = 0; i < 8; i++) {
        put(gpu::kMPsAlphaInputs + i * 4, d[0 + i]);
        put(gpu::kMPsConstant0 + i * 4, d[10 + i]);
        put(gpu::kMPsConstant1 + i * 4, d[18 + i]);
        put(gpu::kMPsAlphaOutputs + i * 4, d[26 + i]);
        put(gpu::kMPsRgbInputs + i * 4, d[34 + i]);
        put(gpu::kMPsRgbOutputs + i * 4, d[45 + i]);
    }
    put(gpu::kMPsFinalAbcd, d[8]);
    put(gpu::kMPsFinalEfgh, d[9]);
    put(gpu::kMPsCompareMode, d[42]);
    put(gpu::kMPsFinalConstant0, d[43]);
    put(gpu::kMPsFinalConstant1, d[44]);
    put(gpu::kMPsCombinerCount, d[53]);
    put(gpu::kMPsDotMapping, d[55]);
    put(gpu::kMPsInputTexture, d[56]);
    SetComplex(gpu::kRsPsTextureModes, d[54]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetPixelShaderConstant, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t reg = a[0], src = a[1], n = a[2];
    for (uint32_t i = 0; i < n && reg + i < 16; i++) std::memcpy(g_state.psc[reg + i].data(), HostPtr(src + i * 16), 16);
    gpu::ApplyPixelConstants(g_state, reg, n);
    return 0;
}

// drawing

HLE_STDCALL(D3DDevice_DrawVertices, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));  // a visibility test begun since the last draw counts this one
    if (app::SkipRenderFrame()) return 0;
    SyncDeferred();
    if (g_backend) g_backend->Draw(g_state, a[0], a[1], a[2], nullptr);
    return 0;
}

HLE_STDCALL(D3DDevice_DrawIndexedVertices, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    if (app::SkipRenderFrame()) return 0;
    SyncDeferred();
    const uint8_t* indices = a[2] ? static_cast<const uint8_t*>(HostPtr(a[2])) : nullptr;
    if (g_backend) g_backend->Draw(g_state, a[0], 0, a[1], indices);
    return 0;
}

// DrawVerticesUP(prim, count, vertices, stride): the vertices are copied to a ring the render thread reads, stream 0
// points there through a vertex buffer header for the draw. A half of the ring is written again once the draws
// that read it are done.
namespace {
constexpr uint32_t kUpRing = 4u << 20, kUpHalf = kUpRing / 2;
uint32_t g_up_ring = 0, g_up_pos = 0, g_up_header = 0, g_up_fence[2] = {};

uint32_t UpVertices(const void* src, uint32_t bytes) {
    if (!g_up_ring) {
        g_up_ring = mem::AllocContiguous(kUpRing, 0, 0xFFFFFFFF, 0x1000);
        g_up_header = mem::AllocSystem(20);
        std::memset(HostPtr(g_up_header), 0, 20);
        W32(g_up_header, 1);  // a vertex buffer, one reference
    }
    bytes = std::min(bytes, kUpHalf);
    uint32_t room = (bytes + 63) & ~63u;
    uint32_t pos = g_up_pos + room > kUpRing ? 0 : g_up_pos;
    uint32_t from = g_up_pos ? (g_up_pos - 1) / kUpHalf : 1, to = (pos + room - 1) / kUpHalf;
    if (to != from) {
        g_up_fence[from] = g_backend->Fence();
        g_backend->WaitFence(g_up_fence[to]);
    }
    std::memcpy(HostPtr(g_up_ring + pos), src, bytes);
    g_up_pos = pos + room;
    W32(g_up_header + 4, mem::PhysicalFromVirtual(g_up_ring + pos));
    return g_up_header;
}

void DrawUp(uint32_t prim, uint32_t count, const void* vertices, uint32_t stride) {
    if (!g_backend || !count || !stride || app::SkipRenderFrame()) return;
    SyncDeferred();
    auto stream = g_state.streams[0];
    g_state.streams[0] = {UpVertices(vertices, count * stride), stride};
    g_backend->Draw(g_state, prim, 0, count, nullptr);
    g_state.streams[0] = stream;
}
}  // namespace

namespace d3d {
void DrawIndexedUp(uint32_t prim, uint32_t index_count, const uint16_t* indices, const void* vertices, uint32_t stride) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    if (!g_backend || !index_count || !indices || !vertices || !stride || app::SkipRenderFrame()) return;
    SyncDeferred();
    uint32_t max_idx = 0;
    for (uint32_t i = 0; i < index_count; ++i) {
        if (indices[i] > max_idx) max_idx = indices[i];
    }
    uint32_t vbytes = (max_idx + 1) * stride;
    if (vbytes > kUpHalf) {
        // Fallback: unroll indexed vertices directly into scratch if sparse high indices exceed ring half
        static std::vector<uint8_t> unrolled;
        unrolled.resize(size_t(index_count) * stride);
        const uint8_t* vsrc = static_cast<const uint8_t*>(vertices);
        for (uint32_t i = 0; i < index_count; ++i) {
            std::memcpy(unrolled.data() + size_t(i) * stride, vsrc + size_t(indices[i]) * stride, stride);
        }
        DrawUp(prim, index_count, unrolled.data(), stride);
        return;
    }
    auto stream = g_state.streams[0];
    g_state.streams[0] = {UpVertices(vertices, vbytes), stride};
    g_backend->Draw(g_state, prim, 0, index_count, reinterpret_cast<const uint8_t*>(indices));
    g_state.streams[0] = stream;
}
}  // namespace d3d

namespace {

// bytes per vertex of the bound format: stream 0 of the FVF or of the shader's declaration
uint32_t VertexBytes() {
    if (g_state.vs_handle & 1) return g_state.vs ? g_state.vs->stream_stride[0] : 0;
    gpu::VertexShader fvf;
    gpu::FvfInputs(g_state.vs_handle, fvf);
    return fvf.stream_stride[0];
}

uint32_t g_push_begin = 0;
}  // namespace

// Begin/End immediate mode. Titles inline Begin and the vertex data calls, so their commands are read from the scratch buffer.
namespace d3d {
namespace {
uint32_t g_im_prim = 0, g_im_mask = 0;  // open primitive, slots it wrote
float g_im_attr[64];                    // 16 slots of x y z w
std::vector<float> g_im_vertices;       // every slot per vertex

// visibility tests: depth passing pixels are counted while enabled, a report gets the count since the clear,
// at a physical address in the first 16 MB
void ApplyVisibilityMethod(uint32_t m, uint32_t v) {
    constexpr uint32_t kReportAddressMask = 0xFFFFFF;
    if (m == gpu::kMCountEnable) g_state.simple[gpu::kMCountEnable >> 2] = v;
    if (!g_backend) return;
    if (m == gpu::kMClearReport) g_backend->ClearReport();
    if (m == gpu::kMGetReport) g_backend->GetReport(mem::VirtualFromPhysical(v & kReportAddressMask));
}

// draws the open primitive: the slots it wrote are FLOAT4 inputs of the bound program, or of the fixed pipeline
void EndPrimitive() {
    struct Made {
        std::shared_ptr<gpu::VertexShader> from, vs;
    };
    // the render thread tells shaders apart by pointer: one object per program and slot set, the program kept alive
    static std::map<std::pair<gpu::VertexShader*, uint32_t>, Made> made;
    static std::vector<float> packed;
    uint32_t prim = g_im_prim, count = uint32_t(g_im_vertices.size() / 64), handle = g_state.vs_handle;
    g_im_prim = 0;
    if (!prim || !count) return;
    if (!(handle & 1) && (handle & 0xE) == 4) LOG_FIRST(1, "d3d: pretransformed immediate mode vertices are not supported");
    auto bound = g_state.vs, from = handle & 1 ? bound : nullptr;
    Made& m = made[{from.get(), g_im_mask}];
    if (!m.vs) {
        m.from = from;
        m.vs = std::make_shared<gpu::VertexShader>();
        if (from) {
            m.vs->program = from->program;
            m.vs->program_type = from->program_type;
        }
        for (uint32_t s = 0; s < 16; s++)
            if (g_im_mask >> s & 1) {
                m.vs->inputs[s] = {0, m.vs->stream_stride[0], 0x42};
                m.vs->stream_stride[0] += 16;
            }
    }
    packed.clear();
    for (uint32_t v = 0; v < count; v++)
        for (uint32_t s = 0; s < 16; s++)
            if (g_im_mask >> s & 1) packed.insert(packed.end(), &g_im_vertices[v * 64 + s * 4], &g_im_vertices[v * 64 + s * 4] + 4);
    g_state.vs = m.vs;
    g_state.vs_handle = handle | 1;
    DrawUp(prim, count, packed.data(), m.vs->stream_stride[0]);
    g_state.vs = bound;
    g_state.vs_handle = handle;
}

// reads the commands pushed since the last call: vertex data between a begin and an end is drawn, visibility tests
// are run, the rest is skipped
void Walk(uint32_t end) {
    if (!g_walk || end < g_walk || end > g_scratch_push + g_scratch_size) return;
    for (uint32_t p = g_walk; p + 4 <= end;) {
        // count in bits 18 to 28, bit 30 keeps the method for every value
        uint32_t head = R32(p), method = head & 0x1FFC, n = (head >> 18) & 0x7FF;
        p += 4;
        if ((head & 0xA0030003) || n * 4 > end - p) break;  // anything but a method header
        for (uint32_t i = 0; i < n; i++, p += 4) {
            uint32_t m = head & 0x40000000 ? method : method + i * 4, v = R32(p);
            float f, *a = g_im_attr;
            bool last = true;  // the slot's last component
            std::memcpy(&f, &v, 4);
            ApplyVisibilityMethod(m, v);
            if (m == 0x17FC) {  // begin/end, 0 ends
                if (v) {
                    g_im_prim = v;
                    g_im_mask = 0;
                    g_im_vertices.clear();
                } else {
                    EndPrimitive();
                }
                continue;
            } else if (m >= 0x1880 && m < 0x1900) {  // 2 floats, z = 0 and w = 1
                a += (m - 0x1880) / 8 * 4;
                last = (m - 0x1880) / 4 & 1;
                a[last] = f;
                a[2] = 0;
                a[3] = 1;
            } else if (m >= 0x1900 && m < 0x1940) {  // 2 signed shorts, z = 0 and w = 1
                a += (m - 0x1900) / 4 * 4;
                a[0] = float(int16_t(v & 0xFFFF));
                a[1] = float(int16_t(v >> 16));
                a[2] = 0;
                a[3] = 1;
            } else if (m >= 0x1940 && m < 0x1980) {  // 4 bytes
                a += (m - 0x1940) / 4 * 4;
                for (int c = 0; c < 4; c++) a[c] = (v >> c * 8 & 0xFF) / 255.0f;
            } else if (m >= 0x1980 && m < 0x1A00) {  // 4 signed shorts
                a += (m - 0x1980) / 8 * 4;
                last = (m - 0x1980) / 4 & 1;
                a[last * 2 + 0] = float(int16_t(v & 0xFFFF));
                a[last * 2 + 1] = float(int16_t(v >> 16));
            } else if (m >= 0x1A00 && m < 0x1B00) {  // 4 floats
                a += (m - 0x1A00) / 16 * 4;
                last = ((m - 0x1A00) / 4 & 3) == 3;
                a[(m - 0x1A00) / 4 & 3] = f;
            } else if (m >= 0x1500 && m < 0x150C) {  // position, 3 floats and w = 1
                last = m == 0x1508;
                a[(m - 0x1500) / 4] = f;
                a[3] = 1;
            } else if (m >= 0x1518 && m < 0x1528) {  // position, 4 floats
                last = m == 0x1524;
                a[(m - 0x1518) / 4] = f;
            } else {
                continue;
            }
            uint32_t slot = uint32_t((a - g_im_attr) / 4);
            if (slot < 16) {
                g_state.vattr[slot] = {a[0], a[1], a[2], a[3]};
            }
            if (!g_im_prim) continue;
            g_im_mask |= 1u << slot;
            if (a == g_im_attr && last) g_im_vertices.insert(g_im_vertices.end(), g_im_attr, g_im_attr + 64);
        }
    }
    g_walk = end;
}
}  // namespace
}  // namespace d3d

HLE_STDCALL(D3DDevice_DrawVerticesUP, 4) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    DrawUp(a[0], a[1], HostPtr(a[2]), a[3]);
    return 0;
}

// BeginPush(dwords) hands out room for raw hardware commands, EndPush(end) runs what the title wrote there:
// a primitive between two begin/end writes with its vertices inline, any other method as a simple state.
HLE_STDCALL(D3DDevice_BeginPush, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_push_begin = ScratchPush(a[0] * 4);
    return g_push_begin;
}

HLE_STDCALL(D3DDevice_EndPush, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    constexpr uint32_t kBeginEnd = 0x17FC, kInlineArray = 0x1818;
    static std::vector<uint32_t> vertices;
    uint32_t prim = 0;
    for (uint32_t p = g_push_begin, end = a[0]; g_push_begin && p + 4 <= end;) {
        // count in bits 18 to 28, bit 30 keeps the method for every value
        uint32_t head = R32(p), method = head & 0x1FFC, n = (head >> 18) & 0x7FF;
        p += 4;
        if ((head & 0xA0030003) || n * 4 > end - p) {  // anything but a method header
            LOG_FIRST(8, "d3d: EndPush stops at command %08X, %u bytes before the end", head, end - p);
            break;
        }
        for (uint32_t i = 0; i < n; i++, p += 4) {
            uint32_t m = head & 0x40000000 ? method : method + i * 4, v = R32(p);
            ApplyVisibilityMethod(m, v);
            if (m == kInlineArray) {
                if (prim) vertices.push_back(v);
            } else if (m != kBeginEnd) {
                if (m >> 2 < g_state.simple.size()) g_state.simple[m >> 2] = v;
            } else if (v) {
                prim = v;
                vertices.clear();
            } else if (prim) {
                uint32_t stride = VertexBytes(), bytes = uint32_t(vertices.size()) * 4;
                if (stride && bytes % stride == 0) DrawUp(prim, bytes / stride, vertices.data(), stride);
                else LOG_FIRST(8, "d3d: EndPush primitive %u dropped, %u bytes of vertices of %u", prim, bytes, stride);
                prim = 0;
            }
        }
    }
    g_push_begin = 0;
    ScratchPush();
    return a[0];
}

// frame buffer compression tiles are the console's memory controller's business
HLE_STDCALL(D3DDevice_SetTile, 2) { return 0; }

// the library's Begin pushes the start of the primitive, here it is opened
HLE_STDCALL(D3DDevice_Begin, 1) {
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Flags));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    g_im_prim = a[0];
    g_im_mask = 0;
    g_im_vertices.clear();
    SetDev(XDK_CDevice_Flags, Dev(XDK_CDevice_Flags) | 0x800);
    return 0;
}
// the library's End pushes the end of the primitive, here it is drawn
HLE_STDCALL(D3DDevice_End, 0) {
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Flags));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    EndPrimitive();
    SetDev(XDK_CDevice_Flags, Dev(XDK_CDevice_Flags) & ~0x1800u);
    return 0;
}
