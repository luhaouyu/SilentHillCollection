// PC Direct3D 8.1 COM bridge driving our unified Vulkan 1.1+ backend (gpu::State + gpu::Backend).
#include "win32/win32_bridge.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "gpu/shaders.h"
#include "gpu/state.h"
#include "gpu/texture.h"
#include "gpu/vertex.h"
#include "kernel/memory.h"

namespace win32 {

namespace {

using kernel::R16;
using kernel::R32;
using kernel::W16;
using kernel::W32;

constexpr uint32_t D3D_OK = 0;
constexpr uint32_t D3DERR_INVALIDCALL = 0x8876086Cu;
constexpr uint32_t D3DERR_NOTAVAILABLE = 0x8876086Au;
constexpr uint32_t D3DERR_OUTOFVIDEOMEMORY = 0x8876017Cu;

// PC D3DFORMAT values
enum PcFormat : uint32_t {
    D3DFMT_UNKNOWN = 0,
    D3DFMT_R8G8B8 = 20,
    D3DFMT_A8R8G8B8 = 21,
    D3DFMT_X8R8G8B8 = 22,
    D3DFMT_R5G6B5 = 23,
    D3DFMT_X1R5G5B5 = 24,
    D3DFMT_A1R5G5B5 = 25,
    D3DFMT_A4R4G4B4 = 26,
    D3DFMT_A8 = 28,
    D3DFMT_P8 = 41,
    D3DFMT_L8 = 50,
    D3DFMT_A8L8 = 51,
    D3DFMT_V8U8 = 60,
    D3DFMT_L6V5U5 = 61,
    D3DFMT_D16_LOCKABLE = 70,
    D3DFMT_D32 = 71,
    D3DFMT_D15S1 = 73,
    D3DFMT_D24S8 = 75,
    D3DFMT_D16 = 80,
    D3DFMT_D24X8 = 77,
    D3DFMT_D24X4S4 = 79,
    D3DFMT_INDEX16 = 101,
    D3DFMT_INDEX32 = 102,
    D3DFMT_UYVY = 0x59565955u,
    D3DFMT_YUY2 = 0x32595559u,
    D3DFMT_DXT1 = 0x31545844u,
    D3DFMT_DXT2 = 0x32545844u,
    D3DFMT_DXT3 = 0x33545844u,
    D3DFMT_DXT4 = 0x34545844u,
    D3DFMT_DXT5 = 0x35545844u,
};

struct MappedFmt {
    uint32_t xbox_fmt;
    uint32_t bpp;
    bool compressed;
    uint32_t block_bytes;
};

bool MapPcFormat(uint32_t pc_fmt, MappedFmt& out) {
    switch (pc_fmt) {
        case D3DFMT_A8R8G8B8: out = {0x12, 4, false, 0}; return true;
        case D3DFMT_X8R8G8B8: out = {0x1E, 4, false, 0}; return true;
        case D3DFMT_R5G6B5:   out = {0x11, 2, false, 0}; return true;
        case D3DFMT_X1R5G5B5: out = {0x1C, 2, false, 0}; return true;
        case D3DFMT_A1R5G5B5: out = {0x10, 2, false, 0}; return true;
        case D3DFMT_A4R4G4B4: out = {0x1D, 2, false, 0}; return true;
        case D3DFMT_A8:       out = {0x1F, 1, false, 0}; return true;
        case D3DFMT_L8:       out = {0x13, 1, false, 0}; return true;
        case D3DFMT_A8L8:     out = {0x20, 2, false, 0}; return true;
        case D3DFMT_V8U8:     out = {0x17, 2, false, 0}; return true;
        case D3DFMT_L6V5U5:   out = {0x37, 2, false, 0}; return true;
        case D3DFMT_D24S8:
        case D3DFMT_D24X8:
        case D3DFMT_D24X4S4:  out = {0x2E, 4, false, 0}; return true;
        case D3DFMT_D16:
        case D3DFMT_D16_LOCKABLE: out = {0x30, 2, false, 0}; return true;
        case D3DFMT_DXT1:     out = {0x0C, 0, true, 8};  return true;
        case D3DFMT_DXT2:
        case D3DFMT_DXT3:     out = {0x0E, 0, true, 16}; return true;
        case D3DFMT_DXT4:
        case D3DFMT_DXT5:     out = {0x0F, 0, true, 16}; return true;
        case D3DFMT_YUY2:     out = {0x24, 2, false, 0}; return true;
        case D3DFMT_UYVY:     out = {0x25, 2, false, 0}; return true;
        default: return false;
    }
}

uint32_t Log2U32(uint32_t v) {
    uint32_t n = 0;
    while ((1u << n) < v) n++;
    return n;
}

bool IsPow2(uint32_t v) { return v && ((v & (v - 1)) == 0); }

uint32_t MapPcBlend(uint32_t v) {
    switch (v) {
        case 1:  return 0;       // ZERO
        case 2:  return 1;       // ONE
        case 3:  return 0x300;   // SRCCOLOR
        case 4:  return 0x301;   // INVSRCCOLOR
        case 5:  return 0x302;   // SRCALPHA
        case 6:  return 0x303;   // INVSRCALPHA
        case 7:  return 0x304;   // DESTALPHA
        case 8:  return 0x305;   // INVDESTALPHA
        case 9:  return 0x306;   // DESTCOLOR
        case 10: return 0x307;   // INVDESTCOLOR
        case 11: return 0x308;   // SRCALPHASAT
        default: return 1;
    }
}

uint32_t MapPcBlendOp(uint32_t v) {
    switch (v) {
        case 2: return 0x800A;  // SUBTRACT
        case 3: return 0x800B;  // REVSUBTRACT
        case 4: return 0x8007;  // MIN
        case 5: return 0x8008;  // MAX
        default: return 0x8006; // ADD
    }
}

uint32_t MapPcCmp(uint32_t v) {
    if (v >= 1 && v <= 8) return 0x200u + (v - 1u);
    return 0x207u;  // ALWAYS
}

uint32_t MapPcStencilOp(uint32_t v) {
    switch (v) {
        case 2: return 0;       // ZERO
        case 3: return 0x1E01;  // REPLACE
        case 4: return 0x1E02;  // INCRSAT
        case 5: return 0x1E03;  // DECRSAT
        case 6: return 0x150A;  // INVERT
        case 7: return 0x8507;  // INCR
        case 8: return 0x8508;  // DECR
        default: return 0x1E00; // KEEP
    }
}

uint32_t MapPcCull(uint32_t v) {
    switch (v) {
        case 1: return 0;      // NONE
        case 2: return 0x900;  // CW
        case 3: return 0x901;  // CCW
        default: return 0x901;
    }
}

uint32_t MapPcFill(uint32_t v) {
    switch (v) {
        case 1: return 0x1B00;  // POINT
        case 2: return 0x1B01;  // WIREFRAME
        default: return 0x1B02; // SOLID
    }
}

uint32_t MapPcPrim(uint32_t pc_pt) {
    switch (pc_pt) {
        case 1: return 1;  // POINTLIST
        case 2: return 2;  // LINELIST
        case 3: return 4;  // LINESTRIP
        case 4: return 5;  // TRIANGLELIST
        case 5: return 6;  // TRIANGLESTRIP
        case 6: return 7;  // TRIANGLEFAN
        default: return 5;
    }
}

uint32_t PrimVertexCount(uint32_t pc_pt, uint32_t prim_count) {
    switch (pc_pt) {
        case 1: return prim_count;
        case 2: return prim_count * 2;
        case 3: return prim_count + 1;
        case 4: return prim_count * 3;
        case 5: return prim_count + 2;
        case 6: return prim_count + 2;
        default: return prim_count * 3;
    }
}

uint32_t MapPcTexOp(uint32_t op) {
    // PC D3DTOP -> Xbox gpu/shaders.cpp FfOp
    switch (op) {
        case 1:  return 1;   // DISABLE
        case 2:  return 2;   // SELECTARG1
        case 3:  return 3;   // SELECTARG2
        case 4:  return 4;   // MODULATE
        case 5:  return 5;   // MODULATE2X
        case 6:  return 6;   // MODULATE4X
        case 7:  return 7;   // ADD
        case 8:  return 8;   // ADDSIGNED
        case 9:  return 9;   // ADDSIGNED2X
        case 10: return 10;  // SUBTRACT
        case 11: return 11;  // ADDSMOOTH
        case 12: return 12;  // BLENDDIFFUSEALPHA
        case 13: return 14;  // BLENDTEXTUREALPHA (Xbox 14)
        case 14: return 15;  // BLENDFACTORALPHA (Xbox 15)
        case 15: return 16;  // BLENDTEXTUREALPHAPM (Xbox 16)
        case 16: return 13;  // BLENDCURRENTALPHA (Xbox 13)
        case 17: return 4;   // PREMODULATE -> MODULATE
        case 18: return 18;  // MODULATEALPHA_ADDCOLOR
        case 19: return 19;  // MODULATECOLOR_ADDALPHA
        case 20: return 20;  // MODULATEINVALPHA_ADDCOLOR
        case 21: return 21;  // MODULATEINVCOLOR_ADDALPHA
        case 22: return 4;   // BUMPENVMAP
        case 23: return 4;   // BUMPENVMAPLUMINANCE
        case 24: return 22;  // DOTPRODUCT3 (Xbox 22)
        case 25: return 23;  // MULTIPLYADD (Xbox 23)
        case 26: return 24;  // LERP (Xbox 24)
        default: return 1;
    }
}

// ============================================================================
// Guest D3D8 Resources backed by Xbox-compatible D3DPixelContainer / VB headers
// ============================================================================

struct PcSurface {
    uint32_t id = 0;
    uint32_t com_va = 0;
    uint32_t hdr_va = 0;   // 24-byte D3DPixelContainer for gpu::Describe / vk_backend
    uint32_t data_va = 0;  // contiguous guest pixel memory
    uint32_t width = 0, height = 0;
    uint32_t pc_fmt = D3DFMT_A8R8G8B8;
    uint32_t xbox_fmt = 0x12;
    uint32_t pitch = 0;
    uint32_t usage = 0;
    uint32_t pool = 0;
    uint32_t parent_tex_id = 0;
    uint32_t mip_level = 0;
    bool owns_data = false;
    uint32_t refcount = 1;
};

struct PcTexture {
    uint32_t id = 0;
    uint32_t com_va = 0;
    uint32_t hdr_va = 0;   // 24-byte D3DPixelContainer for gpu::Describe
    uint32_t data_va = 0;
    uint32_t width = 0, height = 0, depth = 1, levels = 1;
    uint32_t pc_fmt = D3DFMT_A8R8G8B8;
    uint32_t xbox_fmt = 0x12;
    uint32_t pitch = 0;
    uint32_t slice_pitch = 0;
    uint32_t usage = 0;
    uint32_t pool = 0;
    bool compressed = false;
    bool pow2_mip = false;
    bool is_cube = false;
    bool is_volume = false;
    std::vector<uint32_t> level_surf_ids;  // for cube: index = face * levels + level
    uint32_t refcount = 1;
};

struct PcBuffer {
    uint32_t id = 0;
    uint32_t com_va = 0;
    uint32_t hdr_va = 0;   // 8-byte header with PhysicalFromVirtual(data_va) at +4 (kResData)
    uint32_t data_va = 0;
    uint32_t length = 0;
    uint32_t usage = 0;
    uint32_t fvf_or_fmt = 0;
    uint32_t pool = 0;
    bool is_index = false;
    uint32_t refcount = 1;
};

struct StateBlock {
    gpu::State state;
    std::array<uint32_t, 256> pc_rs{};
    std::array<std::array<uint32_t, 32>, 8> pc_tss{};
};

std::recursive_mutex g_d3d_lock;
std::unique_ptr<gpu::Backend> g_backend;
gpu::State g_state;
std::array<uint32_t, 256> g_pc_rs{};
std::array<std::array<uint32_t, 32>, 8> g_pc_tss{};
std::array<uint32_t, 8> g_bound_tex_com{};
std::array<uint32_t, 16> g_bound_vb_com{};
uint32_t g_bound_ib_com = 0;
uint32_t g_bound_rt_com = 0;
uint32_t g_bound_zs_com = 0;
uint32_t g_backbuf_com = 0;
uint32_t g_depth_com = 0;
uint32_t g_d3d8_com = 0;
uint32_t g_device_com = 0;
uint32_t g_bb_width = 640, g_bb_height = 480;
uint32_t g_bb_format = D3DFMT_X8R8G8B8;

// Ring buffer + rotating header slots for DrawPrimitiveUP / DrawIndexedPrimitiveUP
// (async Vulkan render thread reads vertices after Draw() returns, so each draw gets its own slice!)
constexpr uint32_t kUpVbRingSize = 4u << 20;  // 4 MB ring
constexpr uint32_t kUpHdrSlots = 1024u;
uint32_t g_up_vb_data = 0;
uint32_t g_up_vb_head = 0;
uint32_t g_up_hdr_ring = 0;
uint32_t g_up_hdr_idx = 0;

// Deferred resource freeing (wait 4 presents so async Vulkan render thread never reads freed memory)
uint64_t g_present_gen = 0;
std::vector<std::pair<uint64_t, uint32_t>> g_deferred_contig;
std::vector<std::pair<uint64_t, uint32_t>> g_deferred_sys;

void QueueContigFree(uint32_t va) {
    if (va) g_deferred_contig.emplace_back(g_present_gen + 4u, va);
}
void QueueSysFree(uint32_t va) {
    if (va) g_deferred_sys.emplace_back(g_present_gen + 4u, va);
}
void DrainDeferredFrees(bool force_all = false) {
    auto drain = [&](std::vector<std::pair<uint64_t, uint32_t>>& q, void (*fn)(uint32_t)) {
        size_t w = 0;
        for (size_t i = 0; i < q.size(); ++i) {
            if (force_all || q[i].first <= g_present_gen) fn(q[i].second);
            else q[w++] = q[i];
        }
        q.resize(w);
    };
    drain(g_deferred_contig, mem::FreeContiguous);
    drain(g_deferred_sys, mem::FreeSystem);
}

uint32_t AllocContigSmart(uint32_t bytes, uint32_t align, const char* tag, uint32_t w = 0, uint32_t h = 0) {
    uint32_t va = mem::AllocContiguous(bytes, 0, 0xFFFFFFFFu, align);
    if (!va && !g_deferred_contig.empty()) {
        if (g_backend) g_backend->Flush();
        DrainDeferredFrees(true);
        va = mem::AllocContiguous(bytes, 0, 0xFFFFFFFFu, align);
    }
    if (bytes >= (4u << 20)) {
        LOGI("win32/d3d8: large %s alloc %ux%u (%u KB) -> 0x%08X", tag, w, h, bytes >> 10, va);
    }
    return va;
}

std::unordered_map<uint32_t, std::shared_ptr<PcSurface>> g_surfaces;
std::unordered_map<uint32_t, std::shared_ptr<PcTexture>> g_textures;
std::unordered_map<uint32_t, std::shared_ptr<PcBuffer>> g_buffers;
std::unordered_map<uint32_t, std::shared_ptr<gpu::VertexShader>> g_vshaders;
std::unordered_map<uint32_t, std::shared_ptr<gpu::PixelShader>> g_pshaders;
std::unordered_map<uint32_t, StateBlock> g_state_blocks;
uint32_t g_next_res_id = 1;
uint32_t g_next_vs_handle = 0x10001u;  // bit 0 set -> programmable shader handle
uint32_t g_next_ps_handle = 1;
uint32_t g_next_sb_handle = 1;
bool g_recording_sb = false;
StateBlock g_rec_sb;

// COM vtable guest addresses
uint32_t g_vt_d3d8 = 0;
uint32_t g_vt_dev8 = 0;
uint32_t g_vt_tex8 = 0;
uint32_t g_vt_cubetex8 = 0;
uint32_t g_vt_voltex8 = 0;
uint32_t g_vt_surf8 = 0;
uint32_t g_vt_vb8 = 0;
uint32_t g_vt_ib8 = 0;

struct DispMode { uint32_t w, h, fmt; };
const DispMode kModes[] = {
    {640, 480, D3DFMT_X8R8G8B8},  {800, 600, D3DFMT_X8R8G8B8},
    {1024, 768, D3DFMT_X8R8G8B8}, {1280, 720, D3DFMT_X8R8G8B8},
    {1280, 960, D3DFMT_X8R8G8B8}, {1280, 1024, D3DFMT_X8R8G8B8},
    {640, 480, D3DFMT_R5G6B5},    {800, 600, D3DFMT_R5G6B5},
    {1024, 768, D3DFMT_R5G6B5},   {1280, 720, D3DFMT_R5G6B5},
};

gpu::Surface ToGpuSurface(const PcSurface& s) {
    gpu::Surface gs;
    gs.header = s.hdr_va;
    if (s.hdr_va) {
        gs.data = R32(s.hdr_va + 4);
        gs.format = R32(s.hdr_va + 12);
        gs.size = R32(s.hdr_va + 16);
    }
    return gs;
}

std::shared_ptr<PcSurface> CreateSurfaceObj(uint32_t w, uint32_t h, uint32_t pc_fmt, uint32_t usage, uint32_t pool,
                                            uint32_t existing_data_va = 0, uint32_t existing_pitch = 0,
                                            uint32_t parent_tex_id = 0, uint32_t mip_level = 0) {
    MappedFmt mf{};
    if (!MapPcFormat(pc_fmt, mf)) mf = {0x12, 4, false, 0};
    w = std::max(1u, w);
    h = std::max(1u, h);

    uint32_t pitch = existing_pitch;
    uint32_t bytes = 0;
    if (mf.compressed) {
        uint32_t bw = std::max(1u, (w + 3) / 4);
        uint32_t bh = std::max(1u, (h + 3) / 4);
        if (!pitch) pitch = bw * mf.block_bytes;
        bytes = pitch * bh;
    } else {
        if (!pitch) pitch = (w * mf.bpp + 63u) & ~63u;  // 64-byte aligned for D3DPixelContainer size encoding
        bytes = pitch * h;
    }

    uint32_t data_va = existing_data_va;
    bool owns_data = false;
    if (!data_va) {
        data_va = AllocContigSmart(std::max(bytes, 256u), 0x1000u, "Surface", w, h);
        if (!data_va) return nullptr;
        std::memset(kernel::HostPtr(data_va), 0, bytes);
        owns_data = true;
    }

    uint32_t hdr = mem::AllocSystem(24);
    W32(hdr + 0, 0x00050001u);  // D3DCOMMON_TYPE_SURFACE (0x50000) so DescribeSurface() succeeds!
    W32(hdr + 4, mem::PhysicalFromVirtual(data_va));
    W32(hdr + 8, 0);
    if (mf.compressed) {
        uint32_t lw = Log2U32(w) & 0xFu;
        uint32_t lh = Log2U32(h) & 0xFu;
        W32(hdr + 12, 0x00010021u | (mf.xbox_fmt << 8) | (lw << 20) | (lh << 24));
        W32(hdr + 16, 0);
    } else {
        W32(hdr + 12, 0x00010021u | (mf.xbox_fmt << 8));
        uint32_t pitch64 = std::max(1u, pitch / 64u);
        W32(hdr + 16, ((w - 1u) & 0xFFFu) | (((h - 1u) & 0xFFFu) << 12) | (((pitch64 - 1u) & 0xFFu) << 24));
    }
    W32(hdr + 20, 0);

    auto s = std::make_shared<PcSurface>();
    s->id = g_next_res_id++;
    s->hdr_va = hdr;
    s->data_va = data_va;
    s->width = w;
    s->height = h;
    s->pc_fmt = pc_fmt;
    s->xbox_fmt = mf.xbox_fmt;
    s->pitch = pitch;
    s->usage = usage;
    s->pool = pool;
    s->parent_tex_id = parent_tex_id;
    s->mip_level = mip_level;
    s->owns_data = owns_data;
    s->com_va = AllocComObject(g_vt_surf8, s->id);
    g_surfaces[s->id] = s;
    return s;
}

std::shared_ptr<PcSurface> FindSurface(uint32_t com_va) {
    if (!com_va) return nullptr;
    auto it = g_surfaces.find(R32(com_va + 4));
    return it != g_surfaces.end() ? it->second : nullptr;
}
std::shared_ptr<PcTexture> FindTexture(uint32_t com_va) {
    if (!com_va) return nullptr;
    auto it = g_textures.find(R32(com_va + 4));
    return it != g_textures.end() ? it->second : nullptr;
}
std::shared_ptr<PcBuffer> FindBuffer(uint32_t com_va) {
    if (!com_va) return nullptr;
    auto it = g_buffers.find(R32(com_va + 4));
    return it != g_buffers.end() ? it->second : nullptr;
}

void ResetDefaultState() {
    g_state = gpu::State{};
    g_pc_rs.fill(0);
    for (auto& st : g_pc_tss) st.fill(0);

    // Identity matrices
    auto set_id = [](std::array<float, 16>& m) {
        m.fill(0.0f);
        m[0] = m[5] = m[10] = m[15] = 1.0f;
    };
    set_id(g_state.transforms[2]);    // VIEW
    set_id(g_state.transforms[3]);    // PROJECTION
    set_id(g_state.transforms[256]);  // WORLD
    for (int i = 0; i < 4; ++i) set_id(g_state.transforms[16 + i]);

    // Standard D3D8 default render states
    g_state.rs[gpu::kRsZEnable] = 1;
    g_state.simple[gpu::kMZWriteEnable >> 2] = 1;
    g_state.simple[gpu::kMZFunc >> 2] = 0x203;        // LESSEQUAL
    g_state.simple[gpu::kMAlphaFunc >> 2] = 0x207;    // ALWAYS
    g_state.simple[gpu::kMSrcBlend >> 2] = 1;         // ONE
    g_state.simple[gpu::kMDestBlend >> 2] = 0;        // ZERO
    g_state.simple[gpu::kMBlendOp >> 2] = 0x8006;     // ADD
    g_state.simple[gpu::kMColorWriteEnable >> 2] = 0xFFFFFFFFu;
    g_state.simple[gpu::kMShadeMode >> 2] = 0x1D01;   // GOURAUD
    g_state.simple[gpu::kMStencilFunc >> 2] = 0x207;
    g_state.simple[gpu::kMStencilMask >> 2] = 0xFFFFFFFFu;
    g_state.simple[gpu::kMStencilWriteMask >> 2] = 0xFFFFFFFFu;
    g_state.simple[gpu::kMStencilPass >> 2] = 0x1E00;
    g_state.simple[gpu::kMStencilZFail >> 2] = 0x1E00;
    g_state.rs[gpu::kRsStencilFail] = 0x1E00;
    g_state.rs[gpu::kRsCullMode] = 0x901;             // CCW
    g_state.rs[gpu::kRsFillMode] = 0x1B02;            // SOLID
    g_state.rs[gpu::kRsLighting] = 1;
    g_state.rs[gpu::kRsColorVertex] = 1;
    g_state.rs[gpu::kRsDiffuseMaterialSource] = 1;
    g_state.rs[gpu::kRsSpecularMaterialSource] = 2;
    g_state.rs[gpu::kRsAmbientMaterialSource] = 0;
    g_state.rs[gpu::kRsEmissiveMaterialSource] = 0;
    g_state.rs[gpu::kRsTextureFactor] = 0xFFFFFFFFu;
    g_state.zscale = 16777215.0f;

    // Default texture stage states
    for (int i = 0; i < 4; ++i) {
        auto& t = g_state.tss[size_t(i)];
        t[gpu::kTssColorOp] = (i == 0) ? 4u : 1u;  // stage 0 MODULATE, others DISABLE
        t[gpu::kTssColorArg1] = 2;  // TEXTURE
        t[gpu::kTssColorArg2] = 1;  // CURRENT
        t[gpu::kTssAlphaOp] = (i == 0) ? 2u : 1u;  // stage 0 SELECTARG1, others DISABLE
        t[gpu::kTssAlphaArg1] = 2;
        t[gpu::kTssAlphaArg2] = 1;
        t[gpu::kTssAddressU] = 1;   // WRAP
        t[gpu::kTssAddressV] = 1;
        t[gpu::kTssAddressW] = 1;
        t[gpu::kTssMagFilter] = 2;  // LINEAR
        t[gpu::kTssMinFilter] = 2;
        t[gpu::kTssMipFilter] = 0;
        t[gpu::kTssTexCoordIndex] = uint32_t(i);
        t[gpu::kTssResultArg] = 1;  // CURRENT
    }
}

void ApplyPcRenderState(gpu::State& st, uint32_t rs, uint32_t v) {
    if (rs < g_pc_rs.size()) g_pc_rs[rs] = v;
    switch (rs) {
        case 7:   st.rs[gpu::kRsZEnable] = v ? 1u : 0u; break;
        case 8:   st.rs[gpu::kRsFillMode] = MapPcFill(v); break;
        case 9:   st.simple[gpu::kMShadeMode >> 2] = (v == 1) ? 0x1D00u : 0x1D01u; break;
        case 14:  st.simple[gpu::kMZWriteEnable >> 2] = v ? 1u : 0u; break;
        case 15:  st.simple[gpu::kMAlphaTestEnable >> 2] = v ? 1u : 0u; break;
        case 19:  st.simple[gpu::kMSrcBlend >> 2] = MapPcBlend(v); break;
        case 20:  st.simple[gpu::kMDestBlend >> 2] = MapPcBlend(v); break;
        case 22:  st.rs[gpu::kRsCullMode] = MapPcCull(v); break;
        case 23:  st.simple[gpu::kMZFunc >> 2] = MapPcCmp(v); break;
        case 24:  st.simple[gpu::kMAlphaRef >> 2] = v & 0xFFu; break;
        case 25:  st.simple[gpu::kMAlphaFunc >> 2] = MapPcCmp(v); break;
        case 26:  st.simple[gpu::kMDitherEnable >> 2] = v ? 1u : 0u; break;
        case 27:  st.simple[gpu::kMBlendEnable >> 2] = v ? 1u : 0u; break;
        case 28:  st.rs[gpu::kRsFogEnable] = v ? 1u : 0u; break;
        case 29:  st.rs[gpu::kRsSpecularEnable] = v ? 1u : 0u; break;
        case 34:  st.rs[gpu::kRsFogColor] = v; break;
        case 35:  st.rs[gpu::kRsFogTableMode] = v; break;
        case 36:  st.rs[gpu::kRsFogStart] = v; break;
        case 37:  st.rs[gpu::kRsFogEnd] = v; break;
        case 38:  st.rs[gpu::kRsFogDensity] = v; break;
        case 47:  st.rs[gpu::kRsZBias] = v; break;
        case 48:  st.rs[gpu::kRsRangeFogEnable] = v ? 1u : 0u; break;
        case 52:  st.rs[gpu::kRsStencilEnable] = v ? 1u : 0u; break;
        case 53:  st.rs[gpu::kRsStencilFail] = MapPcStencilOp(v); break;
        case 54:  st.simple[gpu::kMStencilZFail >> 2] = MapPcStencilOp(v); break;
        case 55:  st.simple[gpu::kMStencilPass >> 2] = MapPcStencilOp(v); break;
        case 56:  st.simple[gpu::kMStencilFunc >> 2] = MapPcCmp(v); break;
        case 57:  st.simple[gpu::kMStencilRef >> 2] = v; break;
        case 58:  st.simple[gpu::kMStencilMask >> 2] = v; break;
        case 59:  st.simple[gpu::kMStencilWriteMask >> 2] = v; break;
        case 60:  st.rs[gpu::kRsTextureFactor] = v; break;
        case 128: st.rs[gpu::kRsWrap0] = v; break;
        case 137: st.rs[gpu::kRsLighting] = v ? 1u : 0u; break;
        case 139: st.rs[gpu::kRsAmbient] = v; break;
        case 140: break;  // D3DRS_FOGVERTEXMODE (handled via FOGTABLEMODE == 0)
        case 141: st.rs[gpu::kRsColorVertex] = v ? 1u : 0u; break;
        case 142: st.rs[gpu::kRsLocalViewer] = v ? 1u : 0u; break;
        case 143: st.rs[gpu::kRsNormalizeNormals] = v ? 1u : 0u; break;
        case 145: st.rs[gpu::kRsDiffuseMaterialSource] = v; break;
        case 146: st.rs[gpu::kRsSpecularMaterialSource] = v; break;
        case 147: st.rs[gpu::kRsAmbientMaterialSource] = v; break;
        case 148: st.rs[gpu::kRsEmissiveMaterialSource] = v; break;
        case 151: st.rs[gpu::kRsVertexBlend] = v; break;
        case 154: st.rs[gpu::kRsPointSize] = v; break;
        case 155: st.rs[gpu::kRsPointSizeMin] = v; break;
        case 156: st.rs[gpu::kRsPointSpriteEnable] = v ? 1u : 0u; break;
        case 157: st.rs[gpu::kRsPointScaleEnable] = v ? 1u : 0u; break;
        case 158: st.rs[gpu::kRsPointScaleA] = v; break;
        case 159: st.rs[gpu::kRsPointScaleB] = v; break;
        case 160: st.rs[gpu::kRsPointScaleC] = v; break;
        case 166: st.rs[gpu::kRsPointSizeMax] = v; break;
        case 168: {  // D3DRS_COLORWRITEENABLE (PC bit0=R,1=G,2=B,3=A -> Xbox ARGB bytes)
            uint32_t cw = ((v & 1u) ? 0x00FF0000u : 0u) | ((v & 2u) ? 0x0000FF00u : 0u) |
                          ((v & 4u) ? 0x000000FFu : 0u) | ((v & 8u) ? 0xFF000000u : 0u);
            st.simple[gpu::kMColorWriteEnable >> 2] = cw;
            break;
        }
        case 171: st.simple[gpu::kMBlendOp >> 2] = MapPcBlendOp(v); break;
        default: break;
    }
}

void ApplyPcTexStageState(gpu::State& st, uint32_t stage, uint32_t type, uint32_t v) {
    if (stage < 8 && type < 32) g_pc_tss[stage][type] = v;
    if (stage >= 4) return;
    auto& t = st.tss[stage];
    switch (type) {
        case 1:  t[gpu::kTssColorOp] = MapPcTexOp(v); break;
        case 2:  t[gpu::kTssColorArg1] = v; break;
        case 3:  t[gpu::kTssColorArg2] = v; break;
        case 4:  t[gpu::kTssAlphaOp] = MapPcTexOp(v); break;
        case 5:  t[gpu::kTssAlphaArg1] = v; break;
        case 6:  t[gpu::kTssAlphaArg2] = v; break;
        case 7:  t[gpu::kTssBumpEnvMat00] = v; break;
        case 8:  t[gpu::kTssBumpEnvMat01] = v; break;
        case 9:  t[gpu::kTssBumpEnvMat10] = v; break;
        case 10: t[gpu::kTssBumpEnvMat11] = v; break;
        case 11: t[gpu::kTssTexCoordIndex] = v; break;
        case 13: t[gpu::kTssAddressU] = v; break;
        case 14: t[gpu::kTssAddressV] = v; break;
        case 15: t[gpu::kTssBorderColor] = v; break;
        case 16: t[gpu::kTssMagFilter] = v; break;
        case 17: t[gpu::kTssMinFilter] = v; break;
        case 18: t[gpu::kTssMipFilter] = v; break;
        case 19: t[gpu::kTssMipLodBias] = v; break;
        case 20: t[gpu::kTssMaxMipLevel] = v; break;
        case 21: t[gpu::kTssMaxAnisotropy] = v; break;
        case 22: t[gpu::kTssBumpEnvLScale] = v; break;
        case 23: t[gpu::kTssBumpEnvLOffset] = v; break;
        case 24: t[gpu::kTssTextureTransformFlags] = v; break;
        case 25: t[gpu::kTssAddressW] = v; break;
        case 26: t[gpu::kTssColorArg0] = v; break;
        case 27: t[gpu::kTssAlphaArg0] = v; break;
        case 28: t[gpu::kTssResultArg] = v; break;
        default: break;
    }
}

void ParsePcVertexDecl(const uint32_t* decl, gpu::VertexShader& vs) {
    if (!decl) return;
    int cur_stream = 0;
    uint32_t offset = 0;
    // Map PC D3DVSDT (0..7) -> Xbox D3DVSDT used by gpu/vertex.cpp
    auto map_type = [](uint32_t t, uint32_t& bytes) -> uint32_t {
        switch (t) {
            case 0: bytes = 4;  return 0x12;  // FLOAT1
            case 1: bytes = 8;  return 0x22;  // FLOAT2
            case 2: bytes = 12; return 0x32;  // FLOAT3
            case 3: bytes = 16; return 0x42;  // FLOAT4
            case 4: bytes = 4;  return 0x40;  // D3DCOLOR
            case 5: bytes = 4;  return 0x44;  // UBYTE4
            case 6: bytes = 4;  return 0x25;  // SHORT2
            case 7: bytes = 8;  return 0x45;  // SHORT4
            default: bytes = 0; return 0;
        }
    };
    for (int i = 0; i < 256; ++i) {
        uint32_t tok = decl[i];
        if (tok == 0xFFFFFFFFu) break;  // D3DVSD_END
        uint32_t ttype = (tok >> 29) & 7u;
        if (ttype == 1) {  // D3DVSD_TOKEN_STREAM
            cur_stream = int(tok & 0xFu);
            offset = 0;
        } else if (ttype == 2) {  // D3DVSD_TOKEN_STREAMDATA
            if (tok & 0x10000000u) {  // SKIP
                uint32_t cnt = (tok >> 16) & 0xFu;
                offset += cnt * 4u;
            } else {
                uint32_t reg = tok & 0xFu;
                uint32_t dt = (tok >> 16) & 0xFu;
                uint32_t sz = 0;
                uint32_t xtype = map_type(dt, sz);
                if (reg < 16 && xtype) {
                    vs.inputs[reg] = {cur_stream, offset, xtype};
                }
                offset += sz;
                if (cur_stream >= 0 && cur_stream < 16) vs.stream_stride[size_t(cur_stream)] = offset;
            }
        } else if (ttype == 4) {  // D3DVSD_TOKEN_CONSTMEM
            uint32_t cnt = (tok >> 25) & 0xFu;
            uint32_t reg = tok & 0x7Fu;
            for (uint32_t k = 0; k < cnt; ++k) {
                std::array<float, 4> c{};
                std::memcpy(c.data(), &decl[i + 1 + k * 4], 16);
                vs.constants.push_back({reg + k, c});
            }
            i += int(cnt * 4);
        }
    }
}

void FillDeviceCaps(uint32_t caps_va) {
    if (!caps_va) return;
    // Exact sizeof(D3DCAPS8) = 212 bytes (0xD4); do NOT use sizeof(D3DCAPS9)=292 or it overwrites adjacent globals!
    std::memset(kernel::HostPtr(caps_va), 0, 212);
    // D3DCAPS8 (212 bytes)
    W32(caps_va + 0, 1);              // DeviceType = D3DDEVTYPE_HAL
    W32(caps_va + 4, 0);              // AdapterOrdinal
    W32(caps_va + 8, 0x00020000u);    // Caps = READ_SCANLINE
    W32(caps_va + 12, 0x20000000u);   // Caps2 = FULLSCREENGAMMA
    W32(caps_va + 16, 0);             // Caps3
    W32(caps_va + 20, 0x80000001u);   // PresentationIntervals = ONE | IMMEDIATE
    W32(caps_va + 24, 1);             // CursorCaps
    W32(caps_va + 28, 0x001BBEF0u);   // DevCaps = HWTRANSFORMANDLIGHT | PUREDEVICE | DRAWPRIMITIVES2EX | ...
    W32(caps_va + 32, 0x000001FFu);   // PrimitiveMiscCaps (CULLNONE|CW|CCW|COLORWRITEENABLE|BLENDOP|...)
    W32(caps_va + 36, 0x0017F7F7u);   // RasterCaps (FOGVERTEX|FOGTABLE|MIPMAPLODBIAS|ZBIAS|ANISOTROPY|WFOG|ZFOG)
    W32(caps_va + 40, 0x000000FFu);   // ZCmpCaps (ALL)
    W32(caps_va + 44, 0x00001FFFu);   // SrcBlendCaps (ALL)
    W32(caps_va + 48, 0x00001FFFu);   // DestBlendCaps (ALL)
    W32(caps_va + 52, 0x000000FFu);   // AlphaCmpCaps (ALL)
    W32(caps_va + 56, 0x00084208u);   // ShadeCaps
    W32(caps_va + 60, 0x0001ECE5u);   // TextureCaps (PERSPECTIVE|ALPHA|PROJECTED|CUBEMAP|MIPMAP)
    W32(caps_va + 64, 0x03030700u);   // TextureFilterCaps (MIN/MAG/MIP POINT+LINEAR+ANISO)
    W32(caps_va + 68, 0x03030700u);   // CubeTextureFilterCaps
    W32(caps_va + 72, 0x03030700u);   // VolumeTextureFilterCaps
    W32(caps_va + 76, 0x0000003Fu);   // TextureAddressCaps (WRAP|MIRROR|CLAMP|BORDER|INDEPENDENTUV)
    W32(caps_va + 80, 0x0000003Fu);   // VolumeTextureAddressCaps
    W32(caps_va + 84, 0x0000001Fu);   // LineCaps
    W32(caps_va + 88, 2048);          // MaxTextureWidth
    W32(caps_va + 92, 2048);          // MaxTextureHeight
    W32(caps_va + 96, 256);           // MaxVolumeExtent
    W32(caps_va + 100, 0xFFFFFFFFu);  // MaxTextureRepeat
    W32(caps_va + 104, 2048);         // MaxTextureAspectRatio
    W32(caps_va + 108, 16);           // MaxAnisotropy
    float max_w = 1e10f;
    std::memcpy(kernel::HostPtr(caps_va + 112), &max_w, 4);  // MaxVertexW
    float gb = -1e6f, gbp = 1e6f;
    std::memcpy(kernel::HostPtr(caps_va + 116), &gb, 4);
    std::memcpy(kernel::HostPtr(caps_va + 120), &gb, 4);
    std::memcpy(kernel::HostPtr(caps_va + 124), &gbp, 4);
    std::memcpy(kernel::HostPtr(caps_va + 128), &gbp, 4);
    W32(caps_va + 136, 0x000000FFu);  // StencilCaps (ALL)
    W32(caps_va + 140, 0x00100008u);  // FVFCaps (8 texcoord sets | PSIZE)
    W32(caps_va + 144, 0x03FFFFFFu);  // TextureOpCaps (ALL)
    W32(caps_va + 148, 4);            // MaxTextureBlendStages
    W32(caps_va + 152, 4);            // MaxSimultaneousTextures
    W32(caps_va + 156, 0x0000007Fu);  // VertexProcessingCaps
    W32(caps_va + 160, 8);            // MaxActiveLights
    W32(caps_va + 164, 6);            // MaxUserClipPlanes
    W32(caps_va + 168, 4);            // MaxVertexBlendMatrices
    W32(caps_va + 172, 0);            // MaxVertexBlendMatrixIndex
    float max_pt = 64.0f;
    std::memcpy(kernel::HostPtr(caps_va + 176), &max_pt, 4);  // MaxPointSize
    W32(caps_va + 180, 65535);        // MaxPrimitiveCount
    W32(caps_va + 184, 65535);        // MaxVertexIndex
    W32(caps_va + 188, 16);           // MaxStreams
    W32(caps_va + 192, 256);          // MaxStreamStride
    W32(caps_va + 196, 0xFFFE0101u);  // VertexShaderVersion = vs_1_1
    W32(caps_va + 200, 96);           // MaxVertexShaderConst
    W32(caps_va + 204, 0xFFFF0104u);  // PixelShaderVersion = ps_1_4
    float max_ps_val = 8.0f;
    std::memcpy(kernel::HostPtr(caps_va + 208), &max_ps_val, 4);  // MaxPixelShaderValue
}

// Generic COM helpers
WIN32_STDCALL(D3dStubOk1, 1) { (void)a; return D3D_OK; }
WIN32_STDCALL(D3dStubOk2, 2) { (void)a; return D3D_OK; }
WIN32_STDCALL(D3dStubOk3, 3) { (void)a; return D3D_OK; }
WIN32_STDCALL(D3dStubOk4, 4) { (void)a; return D3D_OK; }
WIN32_STDCALL(D3dStubOk5, 5) { (void)a; return D3D_OK; }
WIN32_STDCALL(D3dStubOk6, 6) { (void)a; return D3D_OK; }
WIN32_STDCALL(D3dStubQI, 3) {
    if (a[2]) W32(a[2], a[0]);
    return D3D_OK;
}
WIN32_STDCALL(D3dStubAddRef, 1) { return 2; }
WIN32_STDCALL(D3dStubRelease, 1) { return 1; }

// ============================================================================
// IDirect3DSurface8 (12 methods)
// ============================================================================

WIN32_STDCALL(Surf_AddRef, 1) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (auto s = FindSurface(a[0])) return ++s->refcount;
    return 1;
}
WIN32_STDCALL(Surf_Release, 1) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (auto s = FindSurface(a[0])) {
        if (s->refcount > 1) return --s->refcount;
        // Standalone surface (not owned by backbuffer/depth/texture): reclaim memory safely after 4 frames
        if (!s->parent_tex_id && s->com_va != g_backbuf_com && s->com_va != g_depth_com) {
            if (s->owns_data && s->data_va) QueueContigFree(s->data_va);
            if (s->hdr_va) QueueSysFree(s->hdr_va);
            g_surfaces.erase(s->id);
        }
        return 0;
    }
    return 0;
}
WIN32_STDCALL(Surf_GetDevice, 2) {
    if (a[1]) W32(a[1], g_device_com);
    return D3D_OK;
}
WIN32_STDCALL(Surf_GetContainer, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto s = FindSurface(a[0]);
    if (s && s->parent_tex_id && a[2]) {
        auto it = g_textures.find(s->parent_tex_id);
        if (it != g_textures.end()) {
            it->second->refcount++;
            W32(a[2], it->second->com_va);
            return D3D_OK;
        }
    }
    return D3DERR_INVALIDCALL;
}
WIN32_STDCALL(Surf_GetDesc, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto s = FindSurface(a[0]);
    uint32_t d = a[1];
    if (!s || !d) return D3DERR_INVALIDCALL;
    W32(d + 0, s->pc_fmt);
    W32(d + 4, 1);  // D3DRTYPE_SURFACE
    W32(d + 8, s->usage);
    W32(d + 12, s->pool);
    W32(d + 16, s->pitch * s->height);
    W32(d + 20, 0);  // MultiSampleType
    W32(d + 24, s->width);
    W32(d + 28, s->height);
    return D3D_OK;
}
WIN32_STDCALL(Surf_LockRect, 4) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto s = FindSurface(a[0]);
    uint32_t lr = a[1], rect_va = a[2];
    if (!s || !lr) return D3DERR_INVALIDCALL;
    uint32_t off = 0;
    if (rect_va) {
        uint32_t x = R32(rect_va + 0), y = R32(rect_va + 4);
        MappedFmt mf{};
        MapPcFormat(s->pc_fmt, mf);
        if (mf.compressed) off = (y / 4) * s->pitch + (x / 4) * mf.block_bytes;
        else off = y * s->pitch + x * mf.bpp;
    }
    W32(lr + 0, s->pitch);
    W32(lr + 4, s->data_va + off);
    return D3D_OK;
}
WIN32_STDCALL(Surf_UnlockRect, 1) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (auto s = FindSurface(a[0])) {
        gpu::MarkDirty(s->hdr_va);
        if (s->parent_tex_id) {
            auto it = g_textures.find(s->parent_tex_id);
            if (it != g_textures.end()) gpu::MarkDirty(it->second->hdr_va);
        }
    }
    return D3D_OK;
}

// ============================================================================
// IDirect3DTexture8 (19 methods)
// ============================================================================

WIN32_STDCALL(Tex_AddRef, 1) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (auto t = FindTexture(a[0])) return ++t->refcount;
    return 1;
}
WIN32_STDCALL(Tex_Release, 1) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (auto t = FindTexture(a[0])) {
        if (t->refcount > 1) return --t->refcount;
        for (uint32_t sid : t->level_surf_ids) {
            auto it = g_surfaces.find(sid);
            if (it != g_surfaces.end()) {
                auto& s = it->second;
                if (s->owns_data && s->data_va && s->data_va != t->data_va) QueueContigFree(s->data_va);
                if (s->hdr_va && s->hdr_va != t->hdr_va) QueueSysFree(s->hdr_va);
                g_surfaces.erase(it);
            }
        }
        if (t->data_va) QueueContigFree(t->data_va);
        if (t->hdr_va) QueueSysFree(t->hdr_va);
        g_textures.erase(t->id);
        return 0;
    }
    return 0;
}
WIN32_STDCALL(Tex_GetType, 1) { (void)a; return 3; }  // D3DRTYPE_TEXTURE
WIN32_STDCALL(Tex_GetLevelCount, 1) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto t = FindTexture(a[0]);
    return t ? t->levels : 1;
}
WIN32_STDCALL(Tex_GetLevelDesc, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto t = FindTexture(a[0]);
    uint32_t lvl = a[1], d = a[2];
    if (!t || !d || lvl >= t->level_surf_ids.size()) return D3DERR_INVALIDCALL;
    auto s = g_surfaces[t->level_surf_ids[lvl]];
    W32(d + 0, s->pc_fmt);
    W32(d + 4, 1);
    W32(d + 8, s->usage);
    W32(d + 12, s->pool);
    W32(d + 16, s->pitch * s->height);
    W32(d + 20, 0);
    W32(d + 24, s->width);
    W32(d + 28, s->height);
    return D3D_OK;
}
WIN32_STDCALL(Tex_GetSurfaceLevel, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto t = FindTexture(a[0]);
    uint32_t lvl = a[1], out_pp = a[2];
    if (!t || !out_pp || lvl >= t->level_surf_ids.size()) return D3DERR_INVALIDCALL;
    auto s = g_surfaces[t->level_surf_ids[lvl]];
    s->refcount++;
    W32(out_pp, s->com_va);
    return D3D_OK;
}
WIN32_STDCALL(Tex_LockRect, 5) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto t = FindTexture(a[0]);
    uint32_t lvl = a[1], lr = a[2], rect_va = a[3];
    if (!t || !lr || lvl >= t->level_surf_ids.size()) return D3DERR_INVALIDCALL;
    auto s = g_surfaces[t->level_surf_ids[lvl]];
    uint32_t off = 0;
    if (rect_va) {
        uint32_t x = R32(rect_va + 0), y = R32(rect_va + 4);
        MappedFmt mf{};
        MapPcFormat(s->pc_fmt, mf);
        if (mf.compressed) off = (y / 4) * s->pitch + (x / 4) * mf.block_bytes;
        else off = y * s->pitch + x * mf.bpp;
    }
    W32(lr + 0, s->pitch);
    W32(lr + 4, s->data_va + off);
    return D3D_OK;
}
WIN32_STDCALL(Tex_UnlockRect, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (auto t = FindTexture(a[0])) {
        if (t->hdr_va) gpu::MarkDirty(t->hdr_va);
    }
    return D3D_OK;
}

// ============================================================================
// IDirect3DCubeTexture8 (19 methods — FaceType param on slots 15..18)
// ============================================================================

WIN32_STDCALL(Cube_GetType, 1) { (void)a; return 5; }  // D3DRTYPE_CUBETEXTURE
WIN32_STDCALL(Cube_GetCubeMapSurface, 4) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto t = FindTexture(a[0]);
    uint32_t face = a[1], lvl = a[2], out_pp = a[3];
    if (!t || !out_pp || face >= 6 || lvl >= t->levels) return D3DERR_INVALIDCALL;
    uint32_t idx = face * t->levels + lvl;
    if (idx >= t->level_surf_ids.size()) return D3DERR_INVALIDCALL;
    auto s = g_surfaces[t->level_surf_ids[idx]];
    s->refcount++;
    W32(out_pp, s->com_va);
    return D3D_OK;
}
WIN32_STDCALL(Cube_LockRect, 6) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto t = FindTexture(a[0]);
    uint32_t face = a[1], lvl = a[2], lr = a[3], rect_va = a[4];
    if (!t || !lr || face >= 6 || lvl >= t->levels) return D3DERR_INVALIDCALL;
    uint32_t idx = face * t->levels + lvl;
    if (idx >= t->level_surf_ids.size()) return D3DERR_INVALIDCALL;
    auto s = g_surfaces[t->level_surf_ids[idx]];
    uint32_t off = 0;
    if (rect_va) {
        uint32_t x = R32(rect_va + 0), y = R32(rect_va + 4);
        MappedFmt mf{};
        MapPcFormat(s->pc_fmt, mf);
        if (mf.compressed) off = (y / 4) * s->pitch + (x / 4) * mf.block_bytes;
        else off = y * s->pitch + x * mf.bpp;
    }
    W32(lr + 0, s->pitch);
    W32(lr + 4, s->data_va + off);
    return D3D_OK;
}
WIN32_STDCALL(Cube_UnlockRect, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (auto t = FindTexture(a[0])) {
        if (t->hdr_va) gpu::MarkDirty(t->hdr_va);
    }
    return D3D_OK;
}

// ============================================================================
// IDirect3DVolumeTexture8 (19 methods)
// ============================================================================

WIN32_STDCALL(Vol_GetType, 1) { (void)a; return 4; }  // D3DRTYPE_VOLUMETEXTURE
WIN32_STDCALL(Vol_GetLevelDesc, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto t = FindTexture(a[0]);
    uint32_t lvl = a[1], d = a[2];
    if (!t || !d || lvl >= t->levels) return D3DERR_INVALIDCALL;
    uint32_t lw = std::max(1u, t->width >> lvl);
    uint32_t lh = std::max(1u, t->height >> lvl);
    uint32_t ld = std::max(1u, t->depth >> lvl);
    W32(d + 0, t->pc_fmt);
    W32(d + 4, 2);  // D3DRTYPE_VOLUME
    W32(d + 8, t->usage);
    W32(d + 12, t->pool);
    W32(d + 16, t->slice_pitch * ld);
    W32(d + 20, lw);
    W32(d + 24, lh);
    W32(d + 28, ld);
    return D3D_OK;
}
WIN32_STDCALL(Vol_LockBox, 5) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto t = FindTexture(a[0]);
    uint32_t lvl = a[1], lb = a[2];
    if (!t || !lb || lvl >= t->levels || !t->data_va) return D3DERR_INVALIDCALL;
    W32(lb + 0, t->pitch);
    W32(lb + 4, t->slice_pitch);
    W32(lb + 8, t->data_va);
    return D3D_OK;
}
WIN32_STDCALL(Vol_UnlockBox, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (auto t = FindTexture(a[0])) {
        if (t->hdr_va) gpu::MarkDirty(t->hdr_va);
    }
    return D3D_OK;
}

// ============================================================================
// IDirect3DVertexBuffer8 & IDirect3DIndexBuffer8 (14 methods each)
// ============================================================================

WIN32_STDCALL(Buf_AddRef, 1) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (auto b = FindBuffer(a[0])) return ++b->refcount;
    return 1;
}
WIN32_STDCALL(Buf_Release, 1) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (auto b = FindBuffer(a[0])) {
        if (b->refcount > 1) return --b->refcount;
        if (b->data_va) QueueContigFree(b->data_va);
        if (b->hdr_va) QueueSysFree(b->hdr_va);
        g_buffers.erase(b->id);
        return 0;
    }
    return 0;
}
WIN32_STDCALL(Buf_GetType, 1) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto b = FindBuffer(a[0]);
    return (b && b->is_index) ? 7u : 6u;  // D3DRTYPE_INDEXBUFFER=7, VERTEXBUFFER=6
}
WIN32_STDCALL(Buf_Lock, 5) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto b = FindBuffer(a[0]);
    uint32_t off = a[1], out_pp = a[3];
    if (!b || !out_pp) return D3DERR_INVALIDCALL;
    W32(out_pp, b->data_va + off);
    return D3D_OK;
}
WIN32_STDCALL(Buf_Unlock, 1) { (void)a; return D3D_OK; }
WIN32_STDCALL(Buf_GetDesc, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto b = FindBuffer(a[0]);
    uint32_t d = a[1];
    if (!b || !d) return D3DERR_INVALIDCALL;
    if (b->is_index) {
        W32(d + 0, b->fvf_or_fmt);  // Format (D3DFMT_INDEX16)
        W32(d + 4, 7);
        W32(d + 8, b->usage);
        W32(d + 12, b->pool);
        W32(d + 16, b->length);
    } else {
        W32(d + 0, 100);  // D3DFMT_VERTEXDATA
        W32(d + 4, 6);
        W32(d + 8, b->usage);
        W32(d + 12, b->pool);
        W32(d + 16, b->length);
        W32(d + 20, b->fvf_or_fmt);
    }
    return D3D_OK;
}

// ============================================================================
// IDirect3DDevice8 Methods (97 methods, exact DX8.1 SDK order)
// ============================================================================

WIN32_STDCALL(Dev_TestCooperativeLevel, 1) { (void)a; return D3D_OK; }
WIN32_STDCALL(Dev_GetAvailableTextureMem, 1) { (void)a; return 256u * 1024u * 1024u; }
WIN32_STDCALL(Dev_GetDirect3D, 2) {
    if (a[1]) W32(a[1], g_d3d8_com);
    return D3D_OK;
}
WIN32_STDCALL(Dev_GetDeviceCaps, 2) {
    FillDeviceCaps(a[1]);
    return D3D_OK;
}
WIN32_STDCALL(Dev_GetDisplayMode, 2) {
    if (a[1]) {
        W32(a[1] + 0, g_bb_width);
        W32(a[1] + 4, g_bb_height);
        W32(a[1] + 8, 60);
        W32(a[1] + 12, g_bb_format);
    }
    return D3D_OK;
}
WIN32_STDCALL(Dev_GetCreationParameters, 2) {
    if (a[1]) {
        W32(a[1] + 0, 0);
        W32(a[1] + 4, 1);  // HAL
        W32(a[1] + 8, MainHwnd());
        W32(a[1] + 12, 0x40);  // HARDWARE_VERTEXPROCESSING
    }
    return D3D_OK;
}
WIN32_STDCALL(Dev_ShowCursor, 2) { (void)a; return 0; }

void InitBackBuffers(uint32_t w, uint32_t h, uint32_t bb_fmt) {
    g_bb_width = std::max(64u, w);
    g_bb_height = std::max(64u, h);
    g_bb_format = bb_fmt ? bb_fmt : D3DFMT_X8R8G8B8;
    SetMainWindowSize(g_bb_width, g_bb_height);

    auto bb = CreateSurfaceObj(g_bb_width, g_bb_height, D3DFMT_A8R8G8B8, 1 /*RENDERTARGET*/, 0);
    auto ds = CreateSurfaceObj(g_bb_width, g_bb_height, D3DFMT_D24S8, 2 /*DEPTHSTENCIL*/, 0);
    g_backbuf_com = bb->com_va;
    g_depth_com = ds->com_va;
    g_bound_rt_com = g_backbuf_com;
    g_bound_zs_com = g_depth_com;
    g_state.rt = ToGpuSurface(*bb);
    g_state.zs = ToGpuSurface(*ds);
    g_state.viewport = {0, 0, g_bb_width, g_bb_height, 0.0f, 1.0f};
}

WIN32_STDCALL(Dev_Reset, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t pp = a[1];
    uint32_t w = pp ? R32(pp + 0) : g_bb_width;
    uint32_t h = pp ? R32(pp + 4) : g_bb_height;
    uint32_t fmt = pp ? R32(pp + 8) : g_bb_format;
    if (!w) w = 640;
    if (!h) h = 480;
    if (g_backend) g_backend->Flush();
    InitBackBuffers(w, h, fmt);
    // Keep existing Vulkan swapchain/device alive (VulkanBackend::Init handles guest resize safely if called)
    if (g_backend) g_backend->Init(g_bb_width, g_bb_height);
    LOGI("win32/d3d8: Reset(%ux%u fmt=%u)", g_bb_width, g_bb_height, g_bb_format);
    return D3D_OK;
}

WIN32_STDCALL(Dev_Present, 5) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (g_backend) {
        if (auto bb = FindSurface(g_backbuf_com)) {
            g_backend->Present(ToGpuSurface(*bb));
        }
    }
    ++g_present_gen;
    DrainDeferredFrees();
    app::Pace();
    return D3D_OK;
}

WIN32_STDCALL(Dev_GetBackBuffer, 4) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[3]) {
        if (auto s = FindSurface(g_backbuf_com)) s->refcount++;
        W32(a[3], g_backbuf_com);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_SetGammaRamp, 3) {
    uint32_t ramp_va = a[2];
    if (g_backend && ramp_va) {
        uint8_t ramp8[3 * 256];
        for (int ch = 0; ch < 3; ++ch) {
            for (int i = 0; i < 256; ++i) {
                uint16_t v = R16(ramp_va + uint32_t(ch * 256 + i) * 2u);
                ramp8[ch * 256 + i] = uint8_t(v >> 8);
            }
        }
        g_backend->SetGamma(ramp8);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_CreateTexture, 8) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t w = std::max(1u, a[1]), h = std::max(1u, a[2]);
    uint32_t levels = a[3], usage = a[4], pc_fmt = a[5], pool = a[6], out_pp = a[7];
    if (!out_pp) return D3DERR_INVALIDCALL;

    MappedFmt mf{};
    if (!MapPcFormat(pc_fmt, mf)) {
        LOGW("win32/d3d8: CreateTexture unsupported fmt=%u (%ux%u), fallback A8R8G8B8", pc_fmt, w, h);
        pc_fmt = D3DFMT_A8R8G8B8;
        mf = {0x12, 4, false, 0};
    }

    if (levels == 0) {
        levels = 1;
        uint32_t tw = w, th = h;
        while (tw > 1 || th > 1) {
            tw = std::max(1u, tw >> 1);
            th = std::max(1u, th >> 1);
            levels++;
        }
    }

    // Determine whether we can use pow2 mip layout (size==0) or linear single-level layout (size!=0)
    bool use_pow2 = (mf.compressed || (levels > 1 && IsPow2(w) && IsPow2(h))) && IsPow2(w) && IsPow2(h);
    if (!use_pow2) levels = 1;

    uint32_t total_bytes = 0;
    std::vector<uint32_t> lvl_off(levels), lvl_pitch(levels), lvl_w(levels), lvl_h(levels);
    for (uint32_t l = 0; l < levels; ++l) {
        uint32_t lw = std::max(1u, w >> l);
        uint32_t lh = std::max(1u, h >> l);
        lvl_w[l] = lw;
        lvl_h[l] = lh;
        lvl_off[l] = total_bytes;
        if (mf.compressed) {
            uint32_t bw = std::max(1u, (lw + 3u) / 4u);
            uint32_t bh = std::max(1u, (lh + 3u) / 4u);
            lvl_pitch[l] = bw * mf.block_bytes;
            total_bytes += lvl_pitch[l] * bh;
        } else if (use_pow2) {
            // gpu/texture.cpp LevelSize for pow2 linear mip: d.pitch = d.width * bpp, and LevelOffset uses d.linear
            // Note: in texture.cpp, d.linear == true means DecodeLevel only uses d.pitch for level 0!
            // So for uncompressed textures, keep levels=1 with 64-byte aligned pitch when possible,
            // or pack mip0 at offset 0 with exact width*bpp pitch.
            lvl_pitch[l] = lw * mf.bpp;
            total_bytes += lvl_pitch[l] * lh;
        } else {
            lvl_pitch[l] = (lw * mf.bpp + 63u) & ~63u;
            total_bytes += lvl_pitch[l] * lh;
        }
    }
    // For uncompressed mipmapped textures, force level 0 header to 1 level linear so gpu/texture.cpp decodes cleanly
    // while still giving the game valid mip surfaces to write into!
    uint32_t hdr_levels = mf.compressed ? levels : 1u;
    bool hdr_size_zero = mf.compressed && IsPow2(w) && IsPow2(h);
    if (!hdr_size_zero && !mf.compressed) {
        // Align level 0 pitch to 64 bytes so D3DPixelContainer::Size encodes exact pitch!
        lvl_pitch[0] = (w * mf.bpp + 63u) & ~63u;
        uint32_t off = lvl_pitch[0] * h;
        for (uint32_t l = 1; l < levels; ++l) {
            lvl_off[l] = off;
            lvl_pitch[l] = std::max(1u, (w >> l)) * mf.bpp;
            off += lvl_pitch[l] * std::max(1u, (h >> l));
        }
        total_bytes = off;
    }

    uint32_t data_va = AllocContigSmart(std::max(total_bytes, 256u), 0x1000u, "Texture", w, h);
    if (!data_va) return D3DERR_OUTOFVIDEOMEMORY;
    std::memset(kernel::HostPtr(data_va), 0, total_bytes);

    uint32_t hdr = mem::AllocSystem(24);
    W32(hdr + 0, 0x00040001u);  // texture
    W32(hdr + 4, mem::PhysicalFromVirtual(data_va));
    W32(hdr + 8, 0);
    if (hdr_size_zero) {
        uint32_t lw = Log2U32(w) & 0xFu;
        uint32_t lh = Log2U32(h) & 0xFu;
        uint32_t lv = std::clamp(hdr_levels, 1u, 15u);
        W32(hdr + 12, 0x00000021u | (mf.xbox_fmt << 8) | (lv << 16) | (lw << 20) | (lh << 24));
        W32(hdr + 16, 0);
    } else {
        W32(hdr + 12, 0x00010021u | (mf.xbox_fmt << 8));
        uint32_t pitch64 = std::max(1u, lvl_pitch[0] / 64u);
        W32(hdr + 16, ((w - 1u) & 0xFFFu) | (((h - 1u) & 0xFFFu) << 12) | (((pitch64 - 1u) & 0xFFu) << 24));
    }
    W32(hdr + 20, 0);

    auto tex = std::make_shared<PcTexture>();
    tex->id = g_next_res_id++;
    tex->hdr_va = hdr;
    tex->data_va = data_va;
    tex->width = w;
    tex->height = h;
    tex->levels = levels;
    tex->pc_fmt = pc_fmt;
    tex->xbox_fmt = mf.xbox_fmt;
    tex->pitch = lvl_pitch[0];
    tex->usage = usage;
    tex->pool = pool;
    tex->compressed = mf.compressed;
    tex->pow2_mip = hdr_size_zero;
    tex->com_va = AllocComObject(g_vt_tex8, tex->id);

    for (uint32_t l = 0; l < levels; ++l) {
        auto s = CreateSurfaceObj(lvl_w[l], lvl_h[l], pc_fmt, usage, pool,
                                  data_va + lvl_off[l], lvl_pitch[l], tex->id, l);
        tex->level_surf_ids.push_back(s->id);
    }
    g_textures[tex->id] = tex;
    W32(out_pp, tex->com_va);
    return D3D_OK;
}

WIN32_STDCALL(Dev_CreateVolumeTexture, 9) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t w = std::max(1u, a[1]), h = std::max(1u, a[2]), d = std::max(1u, a[3]);
    uint32_t levels = a[4], usage = a[5], pc_fmt = a[6], pool = a[7], out_pp = a[8];
    if (!out_pp) return D3DERR_INVALIDCALL;
    MappedFmt mf{};
    if (!MapPcFormat(pc_fmt, mf)) {
        pc_fmt = D3DFMT_A8R8G8B8;
        mf = {0x12, 4, false, 0};
    }
    uint32_t row_pitch = mf.compressed ? std::max(1u, (w + 3u) / 4u) * mf.block_bytes : ((w * mf.bpp + 63u) & ~63u);
    uint32_t slice_rows = mf.compressed ? std::max(1u, (h + 3u) / 4u) : h;
    uint32_t slice_pitch = row_pitch * slice_rows;
    uint32_t total = std::max(256u, slice_pitch * d);
    uint32_t data_va = mem::AllocContiguous(total, 0, 0xFFFFFFFFu, 0x1000u);
    if (!data_va) return D3DERR_OUTOFVIDEOMEMORY;
    std::memset(kernel::HostPtr(data_va), 0, total);

    auto tex = std::make_shared<PcTexture>();
    tex->id = g_next_res_id++;
    tex->width = w;
    tex->height = h;
    tex->depth = d;
    tex->levels = std::max(1u, levels ? levels : 1u);
    tex->pc_fmt = pc_fmt;
    tex->xbox_fmt = mf.xbox_fmt;
    tex->pitch = row_pitch;
    tex->slice_pitch = slice_pitch;
    tex->usage = usage;
    tex->pool = pool;
    tex->data_va = data_va;
    tex->is_volume = true;
    auto s0 = CreateSurfaceObj(w, h, pc_fmt, usage, pool, data_va, row_pitch, tex->id, 0);
    if (s0) {
        tex->hdr_va = s0->hdr_va;
        tex->level_surf_ids.push_back(s0->id);
    }
    tex->com_va = AllocComObject(g_vt_voltex8, tex->id);
    g_textures[tex->id] = tex;
    W32(out_pp, tex->com_va);
    return D3D_OK;
}

WIN32_STDCALL(Dev_CreateCubeTexture, 7) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t edge = std::max(1u, a[1]), levels = a[2], usage = a[3], pc_fmt = a[4], pool = a[5], out_pp = a[6];
    if (!out_pp) return D3DERR_INVALIDCALL;
    MappedFmt mf{};
    if (!MapPcFormat(pc_fmt, mf)) {
        pc_fmt = D3DFMT_A8R8G8B8;
        mf = {0x12, 4, false, 0};
    }
    if (levels == 0) {
        levels = 1;
        uint32_t te = edge;
        while (te > 1) { te = std::max(1u, te >> 1); levels++; }
    }
    auto tex = std::make_shared<PcTexture>();
    tex->id = g_next_res_id++;
    tex->width = edge;
    tex->height = edge;
    tex->levels = levels;
    tex->pc_fmt = pc_fmt;
    tex->xbox_fmt = mf.xbox_fmt;
    tex->usage = usage;
    tex->pool = pool;
    tex->compressed = mf.compressed;
    tex->is_cube = true;
    tex->level_surf_ids.reserve(6u * levels);
    // Allocate 6 faces x mip levels cleanly so Cube_LockRect(face, level) gets real writable surfaces
    for (uint32_t face = 0; face < 6; ++face) {
        for (uint32_t l = 0; l < levels; ++l) {
            uint32_t le = std::max(1u, edge >> l);
            auto s = CreateSurfaceObj(le, le, pc_fmt, usage, pool, 0, 0, tex->id, l);
            if (!s) return D3DERR_OUTOFVIDEOMEMORY;
            if (face == 0 && l == 0) {
                tex->hdr_va = s->hdr_va;
                tex->data_va = s->data_va;
                tex->pitch = s->pitch;
            }
            tex->level_surf_ids.push_back(s->id);
        }
    }
    tex->com_va = AllocComObject(g_vt_cubetex8, tex->id);
    g_textures[tex->id] = tex;
    W32(out_pp, tex->com_va);
    return D3D_OK;
}

WIN32_STDCALL(Dev_CreateVertexBuffer, 6) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t len = std::max(4u, a[1]), usage = a[2], fvf = a[3], pool = a[4], out_pp = a[5];
    if (!out_pp) return D3DERR_INVALIDCALL;
    uint32_t data_va = mem::AllocContiguous(len, 0, 0xFFFFFFFFu, 0x100u);
    if (!data_va) return D3DERR_OUTOFVIDEOMEMORY;
    std::memset(kernel::HostPtr(data_va), 0, len);
    uint32_t hdr = mem::AllocSystem(16);
    W32(hdr + 0, 0x00010001u);
    W32(hdr + 4, mem::PhysicalFromVirtual(data_va));  // kResData == 4

    auto b = std::make_shared<PcBuffer>();
    b->id = g_next_res_id++;
    b->hdr_va = hdr;
    b->data_va = data_va;
    b->length = len;
    b->usage = usage;
    b->fvf_or_fmt = fvf;
    b->pool = pool;
    b->is_index = false;
    b->com_va = AllocComObject(g_vt_vb8, b->id);
    g_buffers[b->id] = b;
    W32(out_pp, b->com_va);
    return D3D_OK;
}

WIN32_STDCALL(Dev_CreateIndexBuffer, 6) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t len = std::max(4u, a[1]), usage = a[2], fmt = a[3], pool = a[4], out_pp = a[5];
    if (!out_pp) return D3DERR_INVALIDCALL;
    uint32_t data_va = mem::AllocContiguous(len, 0, 0xFFFFFFFFu, 0x100u);
    if (!data_va) return D3DERR_OUTOFVIDEOMEMORY;
    std::memset(kernel::HostPtr(data_va), 0, len);
    uint32_t hdr = mem::AllocSystem(16);
    W32(hdr + 0, 0x00020001u);
    W32(hdr + 4, mem::PhysicalFromVirtual(data_va));

    auto b = std::make_shared<PcBuffer>();
    b->id = g_next_res_id++;
    b->hdr_va = hdr;
    b->data_va = data_va;
    b->length = len;
    b->usage = usage;
    b->fvf_or_fmt = fmt;
    b->pool = pool;
    b->is_index = true;
    b->com_va = AllocComObject(g_vt_ib8, b->id);
    g_buffers[b->id] = b;
    W32(out_pp, b->com_va);
    return D3D_OK;
}

WIN32_STDCALL(Dev_CreateRenderTarget, 7) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto s = CreateSurfaceObj(a[1], a[2], a[3], 1 /*RENDERTARGET*/, 0);
    if (!s || !a[6]) return D3DERR_OUTOFVIDEOMEMORY;
    W32(a[6], s->com_va);
    return D3D_OK;
}

WIN32_STDCALL(Dev_CreateDepthStencilSurface, 6) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto s = CreateSurfaceObj(a[1], a[2], a[3], 2 /*DEPTHSTENCIL*/, 0);
    if (!s || !a[5]) return D3DERR_OUTOFVIDEOMEMORY;
    W32(a[5], s->com_va);
    return D3D_OK;
}

WIN32_STDCALL(Dev_CreateImageSurface, 5) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto s = CreateSurfaceObj(a[1], a[2], a[3], 0, 2 /*SYSTEMMEM*/);
    if (!s || !a[4]) return D3DERR_OUTOFVIDEOMEMORY;
    W32(a[4], s->com_va);
    return D3D_OK;
}

WIN32_STDCALL(Dev_CopyRects, 6) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto src = FindSurface(a[1]);
    auto dst = FindSurface(a[4]);
    if (!src || !dst) return D3DERR_INVALIDCALL;
    if (g_backend) {
        g_backend->Copy(ToGpuSurface(*src), ToGpuSurface(*dst), a[3], a[2], a[5]);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_UpdateTexture, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto src = FindTexture(a[1]);
    auto dst = FindTexture(a[2]);
    if (!src || !dst) return D3DERR_INVALIDCALL;
    uint32_t lvls = std::min(src->levels, dst->levels);
    for (uint32_t l = 0; l < lvls; ++l) {
        auto ss = g_surfaces[src->level_surf_ids[l]];
        auto ds = g_surfaces[dst->level_surf_ids[l]];
        uint32_t copy_rows = std::min(ss->height, ds->height);
        uint32_t row_bytes = std::min(ss->pitch, ds->pitch);
        if (src->compressed) copy_rows = std::max(1u, (copy_rows + 3u) / 4u);
        const uint8_t* sp = static_cast<const uint8_t*>(kernel::HostPtr(ss->data_va));
        uint8_t* dp = static_cast<uint8_t*>(kernel::HostPtr(ds->data_va));
        for (uint32_t y = 0; y < copy_rows; ++y) {
            std::memcpy(dp + size_t(y) * ds->pitch, sp + size_t(y) * ss->pitch, row_bytes);
        }
    }
    gpu::MarkDirty(dst->hdr_va);
    return D3D_OK;
}

WIN32_STDCALL(Dev_SetRenderTarget, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t rt_com = a[1], zs_com = a[2];
    if (rt_com) {
        if (auto rt = FindSurface(rt_com)) {
            g_bound_rt_com = rt_com;
            g_state.rt = ToGpuSurface(*rt);
            g_state.viewport = {0, 0, rt->width, rt->height, 0.0f, 1.0f};
        }
    }
    if (zs_com) {
        if (auto zs = FindSurface(zs_com)) {
            g_bound_zs_com = zs_com;
            g_state.zs = ToGpuSurface(*zs);
        }
    } else {
        g_bound_zs_com = 0;
        g_state.zs = gpu::Surface{};
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_GetRenderTarget, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1]) {
        if (auto s = FindSurface(g_bound_rt_com)) s->refcount++;
        W32(a[1], g_bound_rt_com);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_GetDepthStencilSurface, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1]) {
        if (auto s = FindSurface(g_bound_zs_com)) s->refcount++;
        W32(a[1], g_bound_zs_com);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_Clear, 7) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t count = a[1], rects_va = a[2], pc_flags = a[3], color = a[4];
    float z = ArgF(a, 5);
    uint32_t stencil = a[6];
    uint32_t gflags = 0;
    if (pc_flags & 1u) gflags |= gpu::kClearTarget;
    if (pc_flags & 2u) gflags |= gpu::kClearZ;
    if (pc_flags & 4u) gflags |= gpu::kClearStencil;
    const uint8_t* rects = (count && rects_va) ? static_cast<const uint8_t*>(kernel::HostPtr(rects_va)) : nullptr;
    if (g_backend && gflags) {
        g_backend->Clear(g_state, count, rects, gflags, color, z, stencil);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_SetTransform, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t ts = a[1], mat_va = a[2];
    if (ts < 512 && mat_va) {
        std::memcpy(g_state.transforms[ts].data(), kernel::HostPtr(mat_va), 64);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_GetTransform, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t ts = a[1], mat_va = a[2];
    if (ts < 512 && mat_va) {
        std::memcpy(kernel::HostPtr(mat_va), g_state.transforms[ts].data(), 64);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_MultiplyTransform, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t ts = a[1], mat_va = a[2];
    if (ts < 512 && mat_va) {
        float m[16], r[16];
        std::memcpy(m, kernel::HostPtr(mat_va), 64);
        const float* cur = g_state.transforms[ts].data();
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 4; ++col) {
                r[row * 4 + col] = m[row * 4 + 0] * cur[0 * 4 + col] + m[row * 4 + 1] * cur[1 * 4 + col] +
                                   m[row * 4 + 2] * cur[2 * 4 + col] + m[row * 4 + 3] * cur[3 * 4 + col];
            }
        }
        std::memcpy(g_state.transforms[ts].data(), r, 64);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_SetViewport, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t vp = a[1];
    if (vp) {
        g_state.viewport.x = R32(vp + 0);
        g_state.viewport.y = R32(vp + 4);
        g_state.viewport.w = R32(vp + 8);
        g_state.viewport.h = R32(vp + 12);
        std::memcpy(&g_state.viewport.min_z, kernel::HostPtr(vp + 16), 4);
        std::memcpy(&g_state.viewport.max_z, kernel::HostPtr(vp + 20), 4);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_GetViewport, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t vp = a[1];
    if (vp) {
        W32(vp + 0, g_state.viewport.x);
        W32(vp + 4, g_state.viewport.y);
        W32(vp + 8, g_state.viewport.w);
        W32(vp + 12, g_state.viewport.h);
        std::memcpy(kernel::HostPtr(vp + 16), &g_state.viewport.min_z, 4);
        std::memcpy(kernel::HostPtr(vp + 20), &g_state.viewport.max_z, 4);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_SetMaterial, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1]) std::memcpy(g_state.material.data(), kernel::HostPtr(a[1]), 68);
    return D3D_OK;
}
WIN32_STDCALL(Dev_GetMaterial, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1]) std::memcpy(kernel::HostPtr(a[1]), g_state.material.data(), 68);
    return D3D_OK;
}

WIN32_STDCALL(Dev_SetLight, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1] < 8 && a[2]) std::memcpy(g_state.lights[a[1]].data(), kernel::HostPtr(a[2]), 104);
    return D3D_OK;
}
WIN32_STDCALL(Dev_GetLight, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1] < 8 && a[2]) std::memcpy(kernel::HostPtr(a[2]), g_state.lights[a[1]].data(), 104);
    return D3D_OK;
}
WIN32_STDCALL(Dev_LightEnable, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1] < 8) {
        if (a[2]) g_state.light_enable |= (1u << a[1]);
        else g_state.light_enable &= ~(1u << a[1]);
    }
    return D3D_OK;
}
WIN32_STDCALL(Dev_GetLightEnable, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1] < 8 && a[2]) W32(a[2], (g_state.light_enable >> a[1]) & 1u);
    return D3D_OK;
}

WIN32_STDCALL(Dev_SetRenderState, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    ApplyPcRenderState(g_recording_sb ? g_rec_sb.state : g_state, a[1], a[2]);
    return D3D_OK;
}
WIN32_STDCALL(Dev_GetRenderState, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1] < g_pc_rs.size() && a[2]) W32(a[2], g_pc_rs[a[1]]);
    return D3D_OK;
}

WIN32_STDCALL(Dev_BeginStateBlock, 1) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    g_recording_sb = true;
    g_rec_sb.state = g_state;
    g_rec_sb.pc_rs = g_pc_rs;
    g_rec_sb.pc_tss = g_pc_tss;
    return D3D_OK;
}
WIN32_STDCALL(Dev_EndStateBlock, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    g_recording_sb = false;
    uint32_t h = g_next_sb_handle++;
    g_state_blocks[h] = g_rec_sb;
    if (a[1]) W32(a[1], h);
    return D3D_OK;
}
WIN32_STDCALL(Dev_ApplyStateBlock, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto it = g_state_blocks.find(a[1]);
    if (it != g_state_blocks.end()) {
        // Keep current RT/ZS/viewport/streams/textures unless captured
        auto rt = g_state.rt, zs = g_state.zs;
        auto vp = g_state.viewport;
        g_state = it->second.state;
        g_state.rt = rt;
        g_state.zs = zs;
        g_state.viewport = vp;
        g_pc_rs = it->second.pc_rs;
        g_pc_tss = it->second.pc_tss;
    }
    return D3D_OK;
}
WIN32_STDCALL(Dev_CaptureStateBlock, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    auto it = g_state_blocks.find(a[1]);
    if (it != g_state_blocks.end()) {
        it->second.state = g_state;
        it->second.pc_rs = g_pc_rs;
        it->second.pc_tss = g_pc_tss;
    }
    return D3D_OK;
}
WIN32_STDCALL(Dev_DeleteStateBlock, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    g_state_blocks.erase(a[1]);
    return D3D_OK;
}
WIN32_STDCALL(Dev_CreateStateBlock, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t h = g_next_sb_handle++;
    g_state_blocks[h] = {g_state, g_pc_rs, g_pc_tss};
    if (a[2]) W32(a[2], h);
    return D3D_OK;
}

WIN32_STDCALL(Dev_GetTexture, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1] < 8 && a[2]) {
        uint32_t c = g_bound_tex_com[a[1]];
        if (auto t = FindTexture(c)) t->refcount++;
        W32(a[2], c);
    }
    return D3D_OK;
}
WIN32_STDCALL(Dev_SetTexture, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t st = a[1], tex_com = a[2];
    if (st < 8) g_bound_tex_com[st] = tex_com;
    if (st < 4) {
        auto t = FindTexture(tex_com);
        g_state.textures[st] = t ? t->hdr_va : 0;
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_GetTextureStageState, 4) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1] < 8 && a[2] < 32 && a[3]) W32(a[3], g_pc_tss[a[1]][a[2]]);
    return D3D_OK;
}
WIN32_STDCALL(Dev_SetTextureStageState, 4) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    ApplyPcTexStageState(g_recording_sb ? g_rec_sb.state : g_state, a[1], a[2], a[3]);
    return D3D_OK;
}

WIN32_STDCALL(Dev_ValidateDevice, 2) {
    if (a[1]) W32(a[1], 1);
    return D3D_OK;
}

WIN32_STDCALL(Dev_DrawPrimitive, 4) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t pc_pt = a[1], start_v = a[2], prim_cnt = a[3];
    if (!g_backend || prim_cnt == 0) return D3D_OK;
    uint32_t vcnt = PrimVertexCount(pc_pt, prim_cnt);
    g_backend->Draw(g_state, MapPcPrim(pc_pt), start_v, vcnt, nullptr);
    return D3D_OK;
}

WIN32_STDCALL(Dev_DrawIndexedPrimitive, 6) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t pc_pt = a[1], start_idx = a[4], prim_cnt = a[5];
    if (!g_backend || prim_cnt == 0 || !g_state.index_data) return D3D_OK;
    uint32_t icnt = PrimVertexCount(pc_pt, prim_cnt);
    const uint8_t* idx_ptr = static_cast<const uint8_t*>(kernel::HostPtr(g_state.index_data)) + size_t(start_idx) * 2u;
    g_backend->Draw(g_state, MapPcPrim(pc_pt), 0, icnt, idx_ptr);
    return D3D_OK;
}

void AllocUpVb(uint32_t bytes, uint32_t& out_data_va, uint32_t& out_hdr_va) {
    if (!g_up_vb_data) {
        g_up_vb_data = mem::AllocContiguous(kUpVbRingSize, 0, 0xFFFFFFFFu, 0x1000u);
        g_up_vb_head = 0;
    }
    if (!g_up_hdr_ring) {
        g_up_hdr_ring = mem::AllocSystem(kUpHdrSlots * 16u, 16u);
        g_up_hdr_idx = 0;
    }
    uint32_t aligned = (bytes + 63u) & ~63u;
    if (aligned > kUpVbRingSize) aligned = kUpVbRingSize;
    if (g_up_vb_head + aligned > kUpVbRingSize) {
        g_up_vb_head = 0;
    }
    out_data_va = g_up_vb_data + g_up_vb_head;
    g_up_vb_head += aligned;

    out_hdr_va = g_up_hdr_ring + (g_up_hdr_idx % kUpHdrSlots) * 16u;
    g_up_hdr_idx++;
    W32(out_hdr_va + 0, 0x00010001u);
    W32(out_hdr_va + 4, mem::PhysicalFromVirtual(out_data_va));
}

WIN32_STDCALL(Dev_DrawPrimitiveUP, 5) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t pc_pt = a[1], prim_cnt = a[2], vdata_va = a[3], stride = a[4];
    if (!g_backend || !prim_cnt || !vdata_va || !stride) return D3D_OK;
    uint32_t vcnt = PrimVertexCount(pc_pt, prim_cnt);
    uint32_t bytes = vcnt * stride;
    uint32_t dst_va = 0, hdr_va = 0;
    AllocUpVb(bytes, dst_va, hdr_va);
    std::memcpy(kernel::HostPtr(dst_va), kernel::HostPtr(vdata_va), bytes);
    auto saved_stream = g_state.streams[0];
    g_state.streams[0] = {hdr_va, stride};
    g_backend->Draw(g_state, MapPcPrim(pc_pt), 0, vcnt, nullptr);
    g_state.streams[0] = saved_stream;
    g_bound_vb_com[0] = 0;
    return D3D_OK;
}

WIN32_STDCALL(Dev_DrawIndexedPrimitiveUP, 9) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t pc_pt = a[1], min_v = a[2], num_v = a[3], prim_cnt = a[4];
    uint32_t idata_va = a[5], vdata_va = a[7], stride = a[8];
    if (!g_backend || !prim_cnt || !idata_va || !vdata_va || !stride) return D3D_OK;
    uint32_t icnt = PrimVertexCount(pc_pt, prim_cnt);
    uint32_t vbytes = (min_v + num_v) * stride;
    uint32_t dst_va = 0, hdr_va = 0;
    AllocUpVb(vbytes, dst_va, hdr_va);
    std::memcpy(kernel::HostPtr(dst_va), kernel::HostPtr(vdata_va), vbytes);
    auto saved_stream = g_state.streams[0];
    uint32_t saved_base = g_state.base_vertex;
    g_state.streams[0] = {hdr_va, stride};
    g_state.base_vertex = 0;
    const uint8_t* idx_ptr = static_cast<const uint8_t*>(kernel::HostPtr(idata_va));
    g_backend->Draw(g_state, MapPcPrim(pc_pt), 0, icnt, idx_ptr);
    g_state.streams[0] = saved_stream;
    g_state.base_vertex = saved_base;
    g_bound_vb_com[0] = 0;
    g_bound_ib_com = 0;
    return D3D_OK;
}

WIN32_STDCALL(Dev_CreateVertexShader, 5) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t decl_va = a[1], func_va = a[2], out_h = a[3];
    if (!out_h) return D3DERR_INVALIDCALL;
    auto vs = std::make_shared<gpu::VertexShader>();
    uint32_t handle = g_next_vs_handle;
    g_next_vs_handle += 2;  // keep bit 0 set
    vs->handle = handle;
    if (decl_va) ParsePcVertexDecl(static_cast<const uint32_t*>(kernel::HostPtr(decl_va)), *vs);
    if (func_va) {
        const uint32_t* p = static_cast<const uint32_t*>(kernel::HostPtr(func_va));
        for (size_t i = 0; i < 4096; ++i) {
            vs->program.push_back(p[i]);
            if (p[i] == 0x0000FFFFu) break;  // D3DVS_END
        }
        vs->program_type = vs->program.empty() ? 0 : vs->program[0];
        vs->pc_sm1 = true;
        vs->hash = gpu::Hash(vs->program.data(), vs->program.size() * 4) | 1ull;
    }
    g_vshaders[handle] = vs;
    W32(out_h, handle);
    LOGI("win32/d3d8: CreateVertexShader -> 0x%X (tokens=%zu)", handle, vs->program.size());
    return D3D_OK;
}

WIN32_STDCALL(Dev_SetVertexShader, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t h = a[1];
    g_state.vs_handle = h;
    if (h & 1u) {
        auto it = g_vshaders.find(h);
        g_state.vs = (it != g_vshaders.end()) ? it->second : nullptr;
        if (g_state.vs) {
            for (const auto& c : g_state.vs->constants) {
                if (c.first < 96) g_state.vsc[c.first + 96] = c.second;
            }
        }
    } else {
        g_state.vs.reset();
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_GetVertexShader, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1]) W32(a[1], g_state.vs_handle);
    return D3D_OK;
}

WIN32_STDCALL(Dev_DeleteVertexShader, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    g_vshaders.erase(a[1]);
    return D3D_OK;
}

WIN32_STDCALL(Dev_SetVertexShaderConstant, 4) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t reg = a[1], data_va = a[2], cnt = a[3];
    if (!data_va) return D3D_OK;
    const float* src = static_cast<const float*>(kernel::HostPtr(data_va));
    for (uint32_t i = 0; i < cnt && (reg + i) < 96; ++i) {
        std::memcpy(g_state.vsc[reg + i + 96].data(), src + i * 4, 16);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_GetVertexShaderConstant, 4) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t reg = a[1], data_va = a[2], cnt = a[3];
    if (!data_va) return D3D_OK;
    float* dst = static_cast<float*>(kernel::HostPtr(data_va));
    for (uint32_t i = 0; i < cnt && (reg + i) < 96; ++i) {
        std::memcpy(dst + i * 4, g_state.vsc[reg + i + 96].data(), 16);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_SetStreamSource, 4) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t idx = a[1], vb_com = a[2], stride = a[3];
    if (idx < 16) {
        g_bound_vb_com[idx] = vb_com;
        auto b = FindBuffer(vb_com);
        g_state.streams[idx] = {b ? b->hdr_va : 0u, stride};
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_GetStreamSource, 4) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t idx = a[1];
    if (idx < 16) {
        if (a[2]) {
            if (auto b = FindBuffer(g_bound_vb_com[idx])) b->refcount++;
            W32(a[2], g_bound_vb_com[idx]);
        }
        if (a[3]) W32(a[3], g_state.streams[idx].stride);
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_SetIndices, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t ib_com = a[1], base_v = a[2];
    g_bound_ib_com = ib_com;
    auto b = FindBuffer(ib_com);
    g_state.index_buffer = b ? b->hdr_va : 0u;
    g_state.index_data = b ? b->data_va : 0u;
    g_state.base_vertex = base_v;
    return D3D_OK;
}

WIN32_STDCALL(Dev_GetIndices, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1]) {
        if (auto b = FindBuffer(g_bound_ib_com)) b->refcount++;
        W32(a[1], g_bound_ib_com);
    }
    if (a[2]) W32(a[2], g_state.base_vertex);
    return D3D_OK;
}

WIN32_STDCALL(Dev_CreatePixelShader, 3) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t func_va = a[1], out_h = a[2];
    if (!out_h || !func_va) return D3DERR_INVALIDCALL;
    auto ps = std::make_shared<gpu::PixelShader>();
    ps->handle = g_next_ps_handle++;
    const uint32_t* p = static_cast<const uint32_t*>(kernel::HostPtr(func_va));
    for (size_t i = 0; i < 4096; ++i) {
        ps->pc_bytecode.push_back(p[i]);
        if (p[i] == 0x0000FFFFu) break;  // D3DPS_END
    }
    ps->pc_hash = gpu::Hash(ps->pc_bytecode.data(), ps->pc_bytecode.size() * 4) | 1ull;
    g_pshaders[ps->handle] = ps;
    W32(out_h, ps->handle);
    LOGI("win32/d3d8: CreatePixelShader -> %u (ver=0x%08X tokens=%zu)",
         ps->handle, ps->pc_bytecode.empty() ? 0u : ps->pc_bytecode[0], ps->pc_bytecode.size());
    return D3D_OK;
}

WIN32_STDCALL(Dev_SetPixelShader, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t h = a[1];
    if (!h) {
        g_state.ps.reset();
    } else {
        auto it = g_pshaders.find(h);
        g_state.ps = (it != g_pshaders.end()) ? it->second : nullptr;
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_GetPixelShader, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (a[1]) W32(a[1], g_state.ps ? g_state.ps->handle : 0u);
    return D3D_OK;
}

WIN32_STDCALL(Dev_DeletePixelShader, 2) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    g_pshaders.erase(a[1]);
    return D3D_OK;
}

WIN32_STDCALL(Dev_SetPixelShaderConstant, 4) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t reg = a[1], data_va = a[2], cnt = a[3];
    if (!data_va) return D3D_OK;
    const float* src = static_cast<const float*>(kernel::HostPtr(data_va));
    for (uint32_t i = 0; i < cnt && (reg + i) < 16; ++i) {
        std::memcpy(g_state.psc[reg + i].data(), src + i * 4, 16);
        // Mirror c0..c7 into pc[0..7] via Xbox simple PS constant packing as well
        if (reg + i < 8) {
            uint32_t packed = gpu::PackColor(g_state.psc[reg + i]);
            g_state.simple[(gpu::kMPsConstant0 + (reg + i) * 4) >> 2] = packed;
        }
    }
    return D3D_OK;
}

WIN32_STDCALL(Dev_GetPixelShaderConstant, 4) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t reg = a[1], data_va = a[2], cnt = a[3];
    if (!data_va) return D3D_OK;
    float* dst = static_cast<float*>(kernel::HostPtr(data_va));
    for (uint32_t i = 0; i < cnt && (reg + i) < 16; ++i) {
        std::memcpy(dst + i * 4, g_state.psc[reg + i].data(), 16);
    }
    return D3D_OK;
}

// ============================================================================
// IDirect3D8 Methods (15 methods, indices 0..14)
// ============================================================================

WIN32_STDCALL(D3D_GetAdapterCount, 1) { (void)a; return 1; }

WIN32_STDCALL(D3D_GetAdapterIdentifier, 4) {
    uint32_t id_va = a[3];
    if (!id_va) return D3DERR_INVALIDCALL;
    std::memset(kernel::HostPtr(id_va), 0, 1064);
    std::strcpy(static_cast<char*>(kernel::HostPtr(id_va + 0)), "sh3vk.dll");
    std::strcpy(static_cast<char*>(kernel::HostPtr(id_va + 512)), "Silent Hill Collection Vulkan GPU");
    W32(id_va + 1032, 0x10DEu);  // VendorId (NVIDIA)
    W32(id_va + 1036, 0x0250u);  // DeviceId (GeForce4 Ti 4600)
    return D3D_OK;
}

WIN32_STDCALL(D3D_GetAdapterModeCount, 2) {
    (void)a;
    return uint32_t(std::size(kModes));
}

WIN32_STDCALL(D3D_EnumAdapterModes, 4) {
    uint32_t idx = a[2], out_va = a[3];
    if (!out_va || idx >= std::size(kModes)) return D3DERR_INVALIDCALL;
    W32(out_va + 0, kModes[idx].w);
    W32(out_va + 4, kModes[idx].h);
    W32(out_va + 8, 60);
    W32(out_va + 12, kModes[idx].fmt);
    return D3D_OK;
}

WIN32_STDCALL(D3D_GetAdapterDisplayMode, 3) {
    uint32_t out_va = a[2];
    if (!out_va) return D3DERR_INVALIDCALL;
    W32(out_va + 0, 1280);
    W32(out_va + 4, 720);
    W32(out_va + 8, 60);
    W32(out_va + 12, D3DFMT_X8R8G8B8);
    return D3D_OK;
}

WIN32_STDCALL(D3D_CheckDeviceType, 6) {
    uint32_t bb_fmt = a[4];
    if (bb_fmt == D3DFMT_X8R8G8B8 || bb_fmt == D3DFMT_A8R8G8B8 || bb_fmt == D3DFMT_R5G6B5) return D3D_OK;
    return D3DERR_NOTAVAILABLE;
}

WIN32_STDCALL(D3D_CheckDeviceFormat, 7) {
    uint32_t fmt = a[6];
    MappedFmt mf{};
    return MapPcFormat(fmt, mf) ? D3D_OK : D3DERR_NOTAVAILABLE;
}

WIN32_STDCALL(D3D_CheckDeviceMultiSampleType, 6) {
    uint32_t ms = a[5];
    return (ms <= 1) ? D3D_OK : D3DERR_NOTAVAILABLE;
}

WIN32_STDCALL(D3D_CheckDepthStencilMatch, 6) {
    (void)a;
    return D3D_OK;
}

WIN32_STDCALL(D3D_GetDeviceCaps, 4) {
    FillDeviceCaps(a[3]);
    return D3D_OK;
}

WIN32_STDCALL(D3D_GetAdapterMonitor, 2) {
    (void)a;
    return 0x00010001u;  // dummy HMONITOR
}

WIN32_STDCALL(D3D_CreateDevice, 7) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    uint32_t pp = a[5], out_dev = a[6];
    if (!out_dev) return D3DERR_INVALIDCALL;
    uint32_t w = pp ? R32(pp + 0) : 640;
    uint32_t h = pp ? R32(pp + 4) : 480;
    uint32_t fmt = pp ? R32(pp + 8) : D3DFMT_X8R8G8B8;
    if (!w) w = 640;
    if (!h) h = 480;

    ResetDefaultState();
    if (!g_backend) {
        g_backend = gpu::CreateThreadedBackend(gpu::CreateBackend());
    }
    InitBackBuffers(w, h, fmt);
    if (!g_backend->Init(g_bb_width, g_bb_height)) {
        LOGE("win32/d3d8: Vulkan backend Init(%ux%u) failed!", g_bb_width, g_bb_height);
        return D3DERR_NOTAVAILABLE;
    }

    g_device_com = AllocComObject(g_vt_dev8, 1);
    W32(out_dev, g_device_com);
    LOGI("win32/d3d8: CreateDevice(%ux%u fmt=%u) -> 0x%08X (Vulkan active)", g_bb_width, g_bb_height, fmt, g_device_com);
    return D3D_OK;
}

WIN32_STDCALL(Direct3DCreate8, 1) {
    std::lock_guard<std::recursive_mutex> lk(g_d3d_lock);
    if (!g_d3d8_com) g_d3d8_com = AllocComObject(g_vt_d3d8, 1);
    LOGI("win32/d3d8: Direct3DCreate8(sdk=%u) -> 0x%08X", a[0], g_d3d8_com);
    return g_d3d8_com;
}

}  // namespace

void RegisterD3D8Imports() {
    static X86Func* const kD3d8Vt[] = {
        thunk_D3dStubQI, thunk_D3dStubAddRef, thunk_D3dStubRelease,
        thunk_D3dStubOk2,                     // 3 RegisterSoftwareDevice
        thunk_D3D_GetAdapterCount,            // 4
        thunk_D3D_GetAdapterIdentifier,       // 5
        thunk_D3D_GetAdapterModeCount,        // 6
        thunk_D3D_EnumAdapterModes,           // 7
        thunk_D3D_GetAdapterDisplayMode,      // 8
        thunk_D3D_CheckDeviceType,            // 9
        thunk_D3D_CheckDeviceFormat,          // 10
        thunk_D3D_CheckDeviceMultiSampleType, // 11
        thunk_D3D_CheckDepthStencilMatch,     // 12 (0x30)
        thunk_D3D_GetDeviceCaps,              // 13 (0x34)
        thunk_D3D_GetAdapterMonitor,          // 14 (0x38)
        thunk_D3D_CreateDevice,               // 15 (0x3C)
    };
    g_vt_d3d8 = MakeComVtable(kD3d8Vt, std::size(kD3d8Vt));

    static X86Func* const kSurf8Vt[] = {
        thunk_D3dStubQI, thunk_Surf_AddRef, thunk_Surf_Release,
        thunk_Surf_GetDevice,     // 3
        thunk_D3dStubOk5,         // 4 SetPrivateData
        thunk_D3dStubOk4,         // 5 GetPrivateData
        thunk_D3dStubOk2,         // 6 FreePrivateData
        thunk_Surf_GetContainer,  // 7
        thunk_Surf_GetDesc,       // 8
        thunk_Surf_LockRect,      // 9
        thunk_Surf_UnlockRect,    // 10
    };
    g_vt_surf8 = MakeComVtable(kSurf8Vt, std::size(kSurf8Vt));

    static X86Func* const kTex8Vt[] = {
        thunk_D3dStubQI, thunk_Tex_AddRef, thunk_Tex_Release,
        thunk_Surf_GetDevice,     // 3
        thunk_D3dStubOk5,         // 4 SetPrivateData
        thunk_D3dStubOk4,         // 5 GetPrivateData
        thunk_D3dStubOk2,         // 6 FreePrivateData
        thunk_D3dStubOk2,         // 7 SetPriority
        thunk_D3dStubOk1,         // 8 GetPriority
        thunk_D3dStubOk1,         // 9 PreLoad
        thunk_Tex_GetType,        // 10
        thunk_D3dStubOk2,         // 11 SetLOD
        thunk_D3dStubOk1,         // 12 GetLOD
        thunk_Tex_GetLevelCount,  // 13
        thunk_Tex_GetLevelDesc,   // 14
        thunk_Tex_GetSurfaceLevel,// 15
        thunk_Tex_LockRect,       // 16
        thunk_Tex_UnlockRect,     // 17
        thunk_D3dStubOk2,         // 18 AddDirtyRect
    };
    g_vt_tex8 = MakeComVtable(kTex8Vt, std::size(kTex8Vt));

    static X86Func* const kCubeTex8Vt[] = {
        thunk_D3dStubQI, thunk_Tex_AddRef, thunk_Tex_Release,
        thunk_Surf_GetDevice,     // 3
        thunk_D3dStubOk5,         // 4 SetPrivateData
        thunk_D3dStubOk4,         // 5 GetPrivateData
        thunk_D3dStubOk2,         // 6 FreePrivateData
        thunk_D3dStubOk2,         // 7 SetPriority
        thunk_D3dStubOk1,         // 8 GetPriority
        thunk_D3dStubOk1,         // 9 PreLoad
        thunk_Cube_GetType,       // 10
        thunk_D3dStubOk2,         // 11 SetLOD
        thunk_D3dStubOk1,         // 12 GetLOD
        thunk_Tex_GetLevelCount,  // 13
        thunk_Tex_GetLevelDesc,   // 14
        thunk_Cube_GetCubeMapSurface, // 15 (4 args: this, face, level, out)
        thunk_Cube_LockRect,      // 16 (6 args: this, face, level, lr, rect, flags)
        thunk_Cube_UnlockRect,    // 17 (3 args: this, face, level)
        thunk_D3dStubOk3,         // 18 AddDirtyRect (3 args: this, face, rect)
    };
    g_vt_cubetex8 = MakeComVtable(kCubeTex8Vt, std::size(kCubeTex8Vt));

    static X86Func* const kVolTex8Vt[] = {
        thunk_D3dStubQI, thunk_Tex_AddRef, thunk_Tex_Release,
        thunk_Surf_GetDevice,     // 3
        thunk_D3dStubOk5,         // 4 SetPrivateData
        thunk_D3dStubOk4,         // 5 GetPrivateData
        thunk_D3dStubOk2,         // 6 FreePrivateData
        thunk_D3dStubOk2,         // 7 SetPriority
        thunk_D3dStubOk1,         // 8 GetPriority
        thunk_D3dStubOk1,         // 9 PreLoad
        thunk_Vol_GetType,        // 10
        thunk_D3dStubOk2,         // 11 SetLOD
        thunk_D3dStubOk1,         // 12 GetLOD
        thunk_Tex_GetLevelCount,  // 13
        thunk_Vol_GetLevelDesc,   // 14
        thunk_Tex_GetSurfaceLevel,// 15 GetVolumeLevel (3 args)
        thunk_Vol_LockBox,        // 16 (5 args)
        thunk_Vol_UnlockBox,      // 17 (2 args)
        thunk_D3dStubOk2,         // 18 AddDirtyBox (2 args)
    };
    g_vt_voltex8 = MakeComVtable(kVolTex8Vt, std::size(kVolTex8Vt));

    static X86Func* const kBuf8Vt[] = {
        thunk_D3dStubQI, thunk_Buf_AddRef, thunk_Buf_Release,
        thunk_Surf_GetDevice,     // 3
        thunk_D3dStubOk5,         // 4 SetPrivateData
        thunk_D3dStubOk4,         // 5 GetPrivateData
        thunk_D3dStubOk2,         // 6 FreePrivateData
        thunk_D3dStubOk2,         // 7 SetPriority
        thunk_D3dStubOk1,         // 8 GetPriority
        thunk_D3dStubOk1,         // 9 PreLoad
        thunk_Buf_GetType,        // 10
        thunk_Buf_Lock,           // 11
        thunk_Buf_Unlock,         // 12
        thunk_Buf_GetDesc,        // 13
    };
    g_vt_vb8 = MakeComVtable(kBuf8Vt, std::size(kBuf8Vt));
    g_vt_ib8 = g_vt_vb8;

    static X86Func* const kDev8Vt[] = {
        thunk_D3dStubQI, thunk_D3dStubAddRef, thunk_D3dStubRelease,
        thunk_Dev_TestCooperativeLevel,      // 3
        thunk_Dev_GetAvailableTextureMem,    // 4
        thunk_D3dStubOk2,                    // 5 ResourceManagerDiscardBytes
        thunk_Dev_GetDirect3D,               // 6
        thunk_Dev_GetDeviceCaps,             // 7
        thunk_Dev_GetDisplayMode,            // 8
        thunk_Dev_GetCreationParameters,     // 9
        thunk_D3dStubOk4,                    // 10 SetCursorProperties
        thunk_D3dStubOk4,                    // 11 SetCursorPosition
        thunk_Dev_ShowCursor,                // 12
        thunk_D3dStubOk3,                    // 13 CreateAdditionalSwapChain
        thunk_Dev_Reset,                     // 14
        thunk_Dev_Present,                   // 15
        thunk_Dev_GetBackBuffer,             // 16
        thunk_D3dStubOk2,                    // 17 GetRasterStatus
        thunk_Dev_SetGammaRamp,              // 18
        thunk_D3dStubOk2,                    // 19 GetGammaRamp
        thunk_Dev_CreateTexture,             // 20
        thunk_Dev_CreateVolumeTexture,       // 21 CreateVolumeTexture (9 args incl this)
        thunk_Dev_CreateCubeTexture,         // 22 CreateCubeTexture (7 args incl this)
        thunk_Dev_CreateVertexBuffer,        // 23
        thunk_Dev_CreateIndexBuffer,         // 24
        thunk_Dev_CreateRenderTarget,        // 25
        thunk_Dev_CreateDepthStencilSurface, // 26
        thunk_Dev_CreateImageSurface,        // 27
        thunk_Dev_CopyRects,                 // 28
        thunk_Dev_UpdateTexture,             // 29
        thunk_D3dStubOk2,                    // 30 GetFrontBuffer
        thunk_Dev_SetRenderTarget,           // 31
        thunk_Dev_GetRenderTarget,           // 32
        thunk_Dev_GetDepthStencilSurface,    // 33
        thunk_D3dStubOk1,                    // 34 BeginScene
        thunk_D3dStubOk1,                    // 35 EndScene
        thunk_Dev_Clear,                     // 36
        thunk_Dev_SetTransform,              // 37
        thunk_Dev_GetTransform,              // 38
        thunk_Dev_MultiplyTransform,         // 39
        thunk_Dev_SetViewport,               // 40
        thunk_Dev_GetViewport,               // 41
        thunk_Dev_SetMaterial,               // 42
        thunk_Dev_GetMaterial,               // 43
        thunk_Dev_SetLight,                  // 44
        thunk_Dev_GetLight,                  // 45
        thunk_Dev_LightEnable,               // 46
        thunk_Dev_GetLightEnable,            // 47
        thunk_D3dStubOk3,                    // 48 SetClipPlane
        thunk_D3dStubOk3,                    // 49 GetClipPlane
        thunk_Dev_SetRenderState,            // 50
        thunk_Dev_GetRenderState,            // 51
        thunk_Dev_BeginStateBlock,           // 52
        thunk_Dev_EndStateBlock,             // 53
        thunk_Dev_ApplyStateBlock,           // 54
        thunk_Dev_CaptureStateBlock,         // 55
        thunk_Dev_DeleteStateBlock,          // 56
        thunk_Dev_CreateStateBlock,          // 57
        thunk_D3dStubOk2,                    // 58 SetClipStatus
        thunk_D3dStubOk2,                    // 59 GetClipStatus
        thunk_Dev_GetTexture,                // 60
        thunk_Dev_SetTexture,                // 61
        thunk_Dev_GetTextureStageState,      // 62
        thunk_Dev_SetTextureStageState,      // 63
        thunk_Dev_ValidateDevice,            // 64
        thunk_D3dStubOk4,                    // 65 GetInfo
        thunk_D3dStubOk3,                    // 66 SetPaletteEntries
        thunk_D3dStubOk3,                    // 67 GetPaletteEntries
        thunk_D3dStubOk2,                    // 68 SetCurrentTexturePalette
        thunk_D3dStubOk2,                    // 69 GetCurrentTexturePalette
        thunk_Dev_DrawPrimitive,             // 70
        thunk_Dev_DrawIndexedPrimitive,      // 71
        thunk_Dev_DrawPrimitiveUP,           // 72
        thunk_Dev_DrawIndexedPrimitiveUP,    // 73
        thunk_D3dStubOk6,                    // 74 ProcessVertices
        thunk_Dev_CreateVertexShader,        // 75
        thunk_Dev_SetVertexShader,           // 76
        thunk_Dev_GetVertexShader,           // 77
        thunk_Dev_DeleteVertexShader,        // 78
        thunk_Dev_SetVertexShaderConstant,   // 79
        thunk_Dev_GetVertexShaderConstant,   // 80
        thunk_D3dStubOk4,                    // 81 GetVertexShaderDeclaration
        thunk_D3dStubOk4,                    // 82 GetVertexShaderFunction
        thunk_Dev_SetStreamSource,           // 83
        thunk_Dev_GetStreamSource,           // 84
        thunk_Dev_SetIndices,                // 85
        thunk_Dev_GetIndices,                // 86
        thunk_Dev_CreatePixelShader,         // 87
        thunk_Dev_SetPixelShader,            // 88
        thunk_Dev_GetPixelShader,            // 89
        thunk_Dev_DeletePixelShader,         // 90
        thunk_Dev_SetPixelShaderConstant,    // 91
        thunk_Dev_GetPixelShaderConstant,    // 92
        thunk_D3dStubOk4,                    // 93 GetPixelShaderFunction
        thunk_D3dStubOk4,                    // 94 DrawRectPatch
        thunk_D3dStubOk4,                    // 95 DrawTriPatch
        thunk_D3dStubOk2,                    // 96 DeletePatch
    };
    g_vt_dev8 = MakeComVtable(kDev8Vt, std::size(kDev8Vt));

    RegisterImport("d3d8.dll", "Direct3DCreate8", thunk_Direct3DCreate8);
}

}  // namespace win32
