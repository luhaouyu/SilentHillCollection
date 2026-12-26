#pragma once

// Reusable Native Vulkan 1.1 PS2 GS SDK — 4 MiB VRAM, Transfer Engine, CLUT & Texture Decoder
// Zero PCSX2 dependency. Reuses ps2runtime's bit-exact PS2 swizzle tables (gs.cpp).

#include "../gs.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace ps2::gs::vk_native {

inline constexpr std::uint32_t kVramBytes = kMemorySize;  // 4 MiB
inline constexpr std::uint32_t kVramPages = kVramBytes / 8192u;  // 512 pages of 8 KiB

struct TransferState {
    bool active = false;
    std::uint32_t dir = 3;  // 0=host->local, 1=local->host, 2=local->local, 3=off
    std::uint32_t sbp = 0, sbw = 1, spsm = 0;
    std::uint32_t dbp = 0, dbw = 1, dpsm = 0;
    std::uint32_t sx = 0, sy = 0, dx = 0, dy = 0;
    std::uint32_t rrw = 0, rrh = 0;
    std::uint32_t cur_x = 0, cur_y = 0;
    std::uint32_t part_bytes = 0;
    std::uint8_t part[4] = {};
};

class GsVram {
public:
    GsVram();

    void reset(bool power_on);

    // Transfer setup & execution
    void start_transfer(std::uint64_t bitbltbuf, std::uint64_t trxpos, std::uint64_t trxreg, std::uint64_t trxdir);
    void write_hwreg(std::uint64_t value);
    void write_image(const std::uint8_t* data, std::uint32_t qwords);
    void read_image(std::uint8_t* data, std::uint32_t qwords);

    // CLUT management (TEX0 + TEXCLUT)
    void load_clut(std::uint64_t tex0, std::uint64_t texclut);

    // Decode texture from 4 MiB VRAM into linear RGBA8888 (out_rgba sized w*h).
    // Returns a version stamp combining touched VRAM pages + active CLUT content hash so GPU texture cache
    // hits 99.9% even when switching CLUTs every draw call.
    std::uint64_t clut_hash(std::uint64_t tex0) const;
    std::uint64_t texture_version(std::uint64_t tex0) const;
    void decode_texture(std::uint64_t tex0, std::uint64_t texa, std::uint32_t& out_w, std::uint32_t& out_h,
                        std::vector<std::uint32_t>& out_rgba) const;

    // Decode display framebuffer from 4 MiB VRAM into linear RGBA8888 (for CPU-uploaded FMVs/logos).
    std::uint64_t region_version(std::uint32_t bp, std::uint32_t bw, std::uint32_t psm,
                                 std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) const;
    std::uint64_t max_page_gen(std::uint32_t bp, std::uint32_t bw, std::uint32_t psm,
                               std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) const;
    std::uint64_t global_gen() const { return global_gen_; }
    void decode_framebuffer(std::uint32_t bp, std::uint32_t bw, std::uint32_t psm,
                            std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h,
                            std::vector<std::uint32_t>& out_rgba) const;

    // Mark a VRAM region written by CPU transfer (invalidates GPU texture/RT cache for those pages)
    void mark_pages_dirty(std::uint32_t bp, std::uint32_t bw, std::uint32_t psm,
                          std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h);
    void mark_all_dirty();

    // Direct access for state save/load
    const TransferState& transfer() const { return xfer_; }
    TransferState& transfer() { return xfer_; }
    const std::uint32_t* clut() const { return clut_; }
    std::uint32_t* clut() { return clut_; }
    std::uint32_t clut_cbp(int idx) const { return clut_cbp_[idx & 1]; }
    void set_clut_cbp(int idx, std::uint32_t v) { clut_cbp_[idx & 1] = v; }
    std::uint64_t clut_generation() const { return clut_gen_; }

private:
    void advance_pixel();
    void execute_local_to_local();
    static std::uint32_t bpp_of(std::uint32_t psm);
    static std::uint32_t expand_rgba16(std::uint16_t c, std::uint64_t texa);
    static void page_range(std::uint32_t bp, std::uint32_t bw, std::uint32_t psm,
                           std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h,
                           std::uint32_t& out_first, std::uint32_t& out_last);

    TransferState xfer_{};
    std::uint32_t clut_[512]{};
    std::uint32_t clut_cbp_[2] = {~0u, ~0u};
    std::uint64_t clut_gen_ = 1;
    std::uint64_t global_gen_ = 1;
    std::array<std::uint64_t, kVramPages> page_gen_{};
};

}  // namespace ps2::gs::vk_native
