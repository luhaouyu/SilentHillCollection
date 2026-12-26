#pragma once

// Reusable Native Vulkan 1.1 PS2 GS SDK — GIF Packet Parser & Primitive Batcher
// Parses PATH1/2/3 GIF packets (PACKED / REGLIST / IMAGE) into flat Vulkan vertex batches.

#include "../backend.hpp"
#include "vk_gs_vram.hpp"

#include <cstdint>
#include <functional>
#include <vector>

namespace ps2::gs::vk_native {

struct GsGpuVertex {
    float x, y, z, fog;     // location 0: NDC x, NDC y, depth [0..1], fog [0..1]
    float r, g, b, a;       // location 1: PS2 color / 128.0 (so 128 == 1.0x modulate)
    float u, v, q, uv_flag; // location 2: (s, t, q, 0.0) or (u/tw, v/th, 1.0, 1.0)
};

struct GsDrawKey {
    std::uint32_t fbp = 0;       // Framebuffer base pointer (in 2048-word blocks, FRAME[8:0])
    std::uint32_t fbw = 10;      // Framebuffer width in 64-pixel units (FRAME[21:16])
    std::uint32_t fpsm = 0;      // Framebuffer pixel format
    std::uint32_t fbmsk = 0;     // Color write mask
    std::uint32_t zbp = 0;       // Depth buffer base pointer
    std::uint32_t zpsm = 0;      // Depth buffer pixel format
    bool zmsk = false;           // Z write disable (ZBUF.ZMSK)

    std::uint64_t tex0 = 0;      // Active TEX0 (when tme=true)
    std::uint64_t tex1 = 0;      // Active TEX1 (filter mode)
    std::uint64_t clamp = 0;     // Active CLAMP
    std::uint64_t texa = 0;      // Active TEXA
    std::uint64_t alpha = 0;     // Active ALPHA (A, B, C, D, FIX)
    std::uint64_t test = 0;      // Active TEST (ATE, ATST, AREF, AFAIL, DATE, DATM, ZTE, ZTST)
    std::uint64_t scissor = 0;   // Active SCISSOR
    std::uint64_t fogcol = 0;    // Active FOGCOL

    std::uint8_t prim_topo = 0;  // 0=triangles, 1=lines, 2=points
    bool tme = false;            // Texture mapping enable
    bool fge = false;            // Fog enable
    bool abe = false;            // Alpha blending enable
    bool iip = true;             // Gouraud shading (true) vs flat (false)
    bool fba = false;            // Alpha correction (FBA)

    bool operator==(const GsDrawKey&) const = default;
};

struct GsDrawBatch {
    GsDrawKey key;
    std::vector<GsGpuVertex> vertices;
};

using BatchSink = std::function<void(const GsDrawBatch&)>;

class GsGifParser {
public:
    explicit GsGifParser(GsVram& vram);

    void reset();
    void transfer(int path, const std::uint8_t* data, std::uint32_t qwc, const BatchSink& sink);
    void end_packet(int path, const BatchSink& sink);
    void gif_reset(const BatchSink& sink);
    void flush(const BatchSink& sink);

    void write_reg(std::uint32_t reg, std::uint64_t value, const BatchSink& sink);

    // State save/load compatibility with ps2::gs::State
    void load_state(const State& state, const Extras& extras);
    void save_state(State& state, Extras& extras) const;
    void load_paths(const PathState (&paths)[4]);

    std::uint64_t total_primitives() const { return total_prims_; }

private:
    struct PathCtx {
        bool active = false;
        std::uint32_t nloop = 0;
        std::uint32_t flg = 0;
        std::uint32_t nreg = 0;
        std::uint32_t cur_reg = 0;
        std::uint64_t regs = 0;
    };

    void handle_packed(std::uint32_t reg, const std::uint8_t* qword, const BatchSink& sink);
    void handle_reglist(std::uint32_t reg, std::uint64_t val, const BatchSink& sink);
    void push_vertex(std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint8_t f, bool kick, const BatchSink& sink);
    void kick_primitive(const BatchSink& sink);
    GsDrawKey build_draw_key() const;
    GsGpuVertex make_gpu_vertex(const Vertex& v, std::uint32_t rtw, std::uint32_t rth,
                                std::uint32_t tw, std::uint32_t th, bool fst, bool use_flat_color,
                                const Vertex& flat_src) const;

    GsVram& vram_;
    State st_{};
    PathCtx paths_[4]{};
    GsDrawBatch current_{};
    bool has_current_ = false;
    std::uint64_t total_prims_ = 0;
};

}  // namespace ps2::gs::vk_native
