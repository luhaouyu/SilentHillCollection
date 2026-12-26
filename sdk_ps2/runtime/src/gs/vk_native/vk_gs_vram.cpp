#include "vk_gs_vram.hpp"

#include <algorithm>
#include <cstring>

namespace ps2::gs::vk_native {

namespace {

inline std::uint32_t page_addr(std::uint32_t bp, std::uint32_t bw, std::uint32_t x, std::uint32_t y,
                               std::uint32_t pw, std::uint32_t ph) {
    const std::uint32_t eff_bw = std::max<std::uint32_t>(1u, bw);
    const std::uint32_t per_row = std::max<std::uint32_t>(1u, (eff_bw * 64u) / pw);
    return (bp * 256u + ((x / pw) + (y / ph) * per_row) * 8192u) & (kVramBytes - 1u);
}

}  // namespace

GsVram::GsVram() {
    page_gen_.fill(1);
}

void GsVram::reset(bool power_on) {
    xfer_ = {};
    if (power_on) {
        std::memset(ps2::gs::memory(), 0, kVramBytes);
        std::memset(clut_, 0, sizeof(clut_));
        clut_cbp_[0] = clut_cbp_[1] = ~0u;
    }
    ++clut_gen_;
    mark_all_dirty();
}

std::uint32_t GsVram::bpp_of(std::uint32_t psm) {
    switch (psm) {
    case PSMCT24:
    case PSMZ24:
        return 24;
    case PSMCT16:
    case PSMCT16S:
    case PSMZ16:
    case PSMZ16S:
        return 16;
    case PSMT8:
    case PSMT8H:
        return 8;
    case PSMT4:
    case PSMT4HL:
    case PSMT4HH:
        return 4;
    default:
        return 32;
    }
}

void GsVram::page_range(std::uint32_t bp, std::uint32_t bw, std::uint32_t psm,
                        std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h,
                        std::uint32_t& out_first, std::uint32_t& out_last) {
    if (!w || !h) {
        out_first = 0;
        out_last = 0;
        return;
    }
    const bool is16 = (bpp_of(psm) == 16u);
    const std::uint32_t pw = (psm == PSMT8 || psm == PSMT4) ? 128u : 64u;
    const std::uint32_t ph = (psm == PSMT4) ? 128u : ((psm == PSMT8 || is16) ? 64u : 32u);
    const std::uint32_t lo = page_addr(bp, bw, x, y, pw, ph) >> 13;
    const std::uint32_t hi = page_addr(bp, bw, x + w - 1u, y + h - 1u, pw, ph) >> 13;
    out_first = lo & (kVramPages - 1u);
    out_last = hi & (kVramPages - 1u);
}

void GsVram::mark_pages_dirty(std::uint32_t bp, std::uint32_t bw, std::uint32_t psm,
                              std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) {
    const std::uint64_t g = ++global_gen_;
    std::uint32_t first = 0, last = 0;
    page_range(bp, bw, psm, x, y, w, h, first, last);
    if (first <= last) {
        for (std::uint32_t p = first; p <= last; ++p) page_gen_[p] = g;
    } else {
        for (std::uint32_t p = first; p < kVramPages; ++p) page_gen_[p] = g;
        for (std::uint32_t p = 0; p <= last; ++p) page_gen_[p] = g;
    }
}

void GsVram::mark_all_dirty() {
    const std::uint64_t g = ++global_gen_;
    page_gen_.fill(g);
}

void GsVram::start_transfer(std::uint64_t bitbltbuf, std::uint64_t trxpos, std::uint64_t trxreg, std::uint64_t trxdir) {
    xfer_.dir = static_cast<std::uint32_t>(trxdir) & 3u;
    xfer_.sbp = static_cast<std::uint32_t>(bitbltbuf) & 0x3FFFu;
    xfer_.sbw = std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(bitbltbuf >> 16) & 0x3Fu);
    xfer_.spsm = static_cast<std::uint32_t>(bitbltbuf >> 24) & 0x3Fu;
    xfer_.dbp = static_cast<std::uint32_t>(bitbltbuf >> 32) & 0x3FFFu;
    xfer_.dbw = std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(bitbltbuf >> 48) & 0x3Fu);
    xfer_.dpsm = static_cast<std::uint32_t>(bitbltbuf >> 56) & 0x3Fu;
    xfer_.sx = static_cast<std::uint32_t>(trxpos) & 0x7FFu;
    xfer_.sy = static_cast<std::uint32_t>(trxpos >> 16) & 0x7FFu;
    xfer_.dx = static_cast<std::uint32_t>(trxpos >> 32) & 0x7FFu;
    xfer_.dy = static_cast<std::uint32_t>(trxpos >> 48) & 0x7FFu;
    xfer_.rrw = static_cast<std::uint32_t>(trxreg) & 0xFFFu;
    xfer_.rrh = static_cast<std::uint32_t>(trxreg >> 32) & 0xFFFu;
    xfer_.cur_x = 0;
    xfer_.cur_y = 0;
    xfer_.part_bytes = 0;

    if (xfer_.rrw == 0 || xfer_.rrh == 0 || xfer_.dir == 3u) {
        xfer_.active = false;
        return;
    }

    if (xfer_.dir == 2u) {
        execute_local_to_local();
        xfer_.active = false;
        return;
    }

    xfer_.active = true;
}

void GsVram::advance_pixel() {
    if (++xfer_.cur_x >= xfer_.rrw) {
        xfer_.cur_x = 0;
        if (++xfer_.cur_y >= xfer_.rrh) {
            xfer_.active = false;
        }
    }
}

void GsVram::execute_local_to_local() {
    for (std::uint32_t y = 0; y < xfer_.rrh; ++y) {
        for (std::uint32_t x = 0; x < xfer_.rrw; ++x) {
            const std::uint32_t px = read_pixel(xfer_.spsm, xfer_.sbp, xfer_.sbw, xfer_.sx + x, xfer_.sy + y);
            write_pixel(xfer_.dpsm, xfer_.dbp, xfer_.dbw, xfer_.dx + x, xfer_.dy + y, px);
        }
    }
    mark_pages_dirty(xfer_.dbp, xfer_.dbw, xfer_.dpsm, xfer_.dx, xfer_.dy, xfer_.rrw, xfer_.rrh);
}

void GsVram::write_hwreg(std::uint64_t value) {
    if (!xfer_.active || xfer_.dir != 0u) return;
    std::uint8_t bytes[8];
    std::memcpy(bytes, &value, 8);

    const std::uint32_t bpp = bpp_of(xfer_.dpsm);
    const std::uint32_t start_y = xfer_.cur_y;

    if (bpp == 32u) {
        for (int i = 0; i < 2 && xfer_.active; ++i) {
            std::uint32_t px = 0;
            std::memcpy(&px, bytes + i * 4, 4);
            write_pixel(xfer_.dpsm, xfer_.dbp, xfer_.dbw, xfer_.dx + xfer_.cur_x, xfer_.dy + xfer_.cur_y, px);
            advance_pixel();
        }
    } else if (bpp == 24u) {
        for (int i = 0; i < 8 && xfer_.active; ++i) {
            xfer_.part[xfer_.part_bytes++] = bytes[i];
            if (xfer_.part_bytes == 3u) {
                const std::uint32_t px = std::uint32_t(xfer_.part[0]) | (std::uint32_t(xfer_.part[1]) << 8) |
                                         (std::uint32_t(xfer_.part[2]) << 16);
                xfer_.part_bytes = 0;
                write_pixel(xfer_.dpsm, xfer_.dbp, xfer_.dbw, xfer_.dx + xfer_.cur_x, xfer_.dy + xfer_.cur_y, px);
                advance_pixel();
            }
        }
    } else if (bpp == 16u) {
        for (int i = 0; i < 4 && xfer_.active; ++i) {
            std::uint16_t px = 0;
            std::memcpy(&px, bytes + i * 2, 2);
            write_pixel(xfer_.dpsm, xfer_.dbp, xfer_.dbw, xfer_.dx + xfer_.cur_x, xfer_.dy + xfer_.cur_y, px);
            advance_pixel();
        }
    } else if (bpp == 8u) {
        for (int i = 0; i < 8 && xfer_.active; ++i) {
            write_pixel(xfer_.dpsm, xfer_.dbp, xfer_.dbw, xfer_.dx + xfer_.cur_x, xfer_.dy + xfer_.cur_y, bytes[i]);
            advance_pixel();
        }
    } else {
        // 4 bpp (2 pixels per byte, low nibble first)
        for (int i = 0; i < 8 && xfer_.active; ++i) {
            write_pixel(xfer_.dpsm, xfer_.dbp, xfer_.dbw, xfer_.dx + xfer_.cur_x, xfer_.dy + xfer_.cur_y, bytes[i] & 0x0Fu);
            advance_pixel();
            if (!xfer_.active) break;
            write_pixel(xfer_.dpsm, xfer_.dbp, xfer_.dbw, xfer_.dx + xfer_.cur_x, xfer_.dy + xfer_.cur_y, bytes[i] >> 4);
            advance_pixel();
        }
    }

    const std::uint32_t end_y = xfer_.active ? xfer_.cur_y : (xfer_.rrh - 1u);
    mark_pages_dirty(xfer_.dbp, xfer_.dbw, xfer_.dpsm, xfer_.dx, xfer_.dy + start_y,
                     xfer_.rrw, (end_y >= start_y ? end_y - start_y + 1u : 1u));
}

void GsVram::write_image(const std::uint8_t* data, std::uint32_t qwords) {
    if (!xfer_.active || xfer_.dir != 0u || !qwords) return;
    const std::uint32_t start_y = xfer_.cur_y;
    const std::uint32_t bpp = bpp_of(xfer_.dpsm);
    const std::size_t nbytes = std::size_t(qwords) * 16u;

    if (bpp == 32u) {
        for (std::size_t off = 0; off + 4u <= nbytes && xfer_.active; off += 4u) {
            std::uint32_t px = 0;
            std::memcpy(&px, data + off, 4);
            write_pixel(xfer_.dpsm, xfer_.dbp, xfer_.dbw, xfer_.dx + xfer_.cur_x, xfer_.dy + xfer_.cur_y, px);
            advance_pixel();
        }
    } else if (bpp == 16u) {
        for (std::size_t off = 0; off + 2u <= nbytes && xfer_.active; off += 2u) {
            std::uint16_t px = 0;
            std::memcpy(&px, data + off, 2);
            write_pixel(xfer_.dpsm, xfer_.dbp, xfer_.dbw, xfer_.dx + xfer_.cur_x, xfer_.dy + xfer_.cur_y, px);
            advance_pixel();
        }
    } else if (bpp == 8u) {
        for (std::size_t off = 0; off < nbytes && xfer_.active; ++off) {
            write_pixel(xfer_.dpsm, xfer_.dbp, xfer_.dbw, xfer_.dx + xfer_.cur_x, xfer_.dy + xfer_.cur_y, data[off]);
            advance_pixel();
        }
    } else if (bpp == 4u) {
        for (std::size_t off = 0; off < nbytes && xfer_.active; ++off) {
            write_pixel(xfer_.dpsm, xfer_.dbp, xfer_.dbw, xfer_.dx + xfer_.cur_x, xfer_.dy + xfer_.cur_y, data[off] & 0x0Fu);
            advance_pixel();
            if (!xfer_.active) break;
            write_pixel(xfer_.dpsm, xfer_.dbp, xfer_.dbw, xfer_.dx + xfer_.cur_x, xfer_.dy + xfer_.cur_y, data[off] >> 4);
            advance_pixel();
        }
    } else {
        // 24 bpp
        for (std::size_t off = 0; off < nbytes && xfer_.active; ++off) {
            xfer_.part[xfer_.part_bytes++] = data[off];
            if (xfer_.part_bytes == 3u) {
                const std::uint32_t px = std::uint32_t(xfer_.part[0]) | (std::uint32_t(xfer_.part[1]) << 8) |
                                         (std::uint32_t(xfer_.part[2]) << 16);
                xfer_.part_bytes = 0;
                write_pixel(xfer_.dpsm, xfer_.dbp, xfer_.dbw, xfer_.dx + xfer_.cur_x, xfer_.dy + xfer_.cur_y, px);
                advance_pixel();
            }
        }
    }

    const std::uint32_t end_y = xfer_.active ? xfer_.cur_y : (xfer_.rrh > 0 ? xfer_.rrh - 1u : 0u);
    mark_pages_dirty(xfer_.dbp, xfer_.dbw, xfer_.dpsm, xfer_.dx, xfer_.dy + start_y,
                     xfer_.rrw, (end_y >= start_y ? end_y - start_y + 1u : 1u));
}

void GsVram::read_image(std::uint8_t* data, std::uint32_t qwords) {
    const std::size_t nbytes = std::size_t(qwords) * 16u;
    std::memset(data, 0, nbytes);
    if (!xfer_.active || xfer_.dir != 1u || !qwords) return;

    const std::uint32_t bpp = bpp_of(xfer_.spsm);
    if (bpp == 32u) {
        for (std::size_t off = 0; off + 4u <= nbytes && xfer_.active; off += 4u) {
            const std::uint32_t px = read_pixel(xfer_.spsm, xfer_.sbp, xfer_.sbw, xfer_.sx + xfer_.cur_x, xfer_.sy + xfer_.cur_y);
            std::memcpy(data + off, &px, 4);
            advance_pixel();
        }
    } else if (bpp == 16u) {
        for (std::size_t off = 0; off + 2u <= nbytes && xfer_.active; off += 2u) {
            const std::uint16_t px = static_cast<std::uint16_t>(
                read_pixel(xfer_.spsm, xfer_.sbp, xfer_.sbw, xfer_.sx + xfer_.cur_x, xfer_.sy + xfer_.cur_y));
            std::memcpy(data + off, &px, 2);
            advance_pixel();
        }
    } else if (bpp == 8u) {
        for (std::size_t off = 0; off < nbytes && xfer_.active; ++off) {
            data[off] = static_cast<std::uint8_t>(
                read_pixel(xfer_.spsm, xfer_.sbp, xfer_.sbw, xfer_.sx + xfer_.cur_x, xfer_.sy + xfer_.cur_y));
            advance_pixel();
        }
    } else if (bpp == 4u) {
        for (std::size_t off = 0; off < nbytes && xfer_.active; ++off) {
            const std::uint8_t lo = static_cast<std::uint8_t>(
                read_pixel(xfer_.spsm, xfer_.sbp, xfer_.sbw, xfer_.sx + xfer_.cur_x, xfer_.sy + xfer_.cur_y)) & 0x0Fu;
            advance_pixel();
            std::uint8_t hi = 0;
            if (xfer_.active) {
                hi = static_cast<std::uint8_t>(
                    read_pixel(xfer_.spsm, xfer_.sbp, xfer_.sbw, xfer_.sx + xfer_.cur_x, xfer_.sy + xfer_.cur_y)) & 0x0Fu;
                advance_pixel();
            }
            data[off] = static_cast<std::uint8_t>(lo | (hi << 4));
        }
    } else {
        // 24 bpp
        for (std::size_t off = 0; off < nbytes && xfer_.active; ++off) {
            if (xfer_.part_bytes == 0u) {
                const std::uint32_t px = read_pixel(xfer_.spsm, xfer_.sbp, xfer_.sbw, xfer_.sx + xfer_.cur_x, xfer_.sy + xfer_.cur_y);
                xfer_.part[0] = static_cast<std::uint8_t>(px & 0xFFu);
                xfer_.part[1] = static_cast<std::uint8_t>((px >> 8) & 0xFFu);
                xfer_.part[2] = static_cast<std::uint8_t>((px >> 16) & 0xFFu);
                xfer_.part_bytes = 3u;
                advance_pixel();
            }
            data[off] = xfer_.part[3u - xfer_.part_bytes];
            --xfer_.part_bytes;
        }
    }
}

void GsVram::load_clut(std::uint64_t tex0, std::uint64_t texclut) {
    const std::uint32_t cld = static_cast<std::uint32_t>(tex0 >> 61) & 7u;
    const std::uint32_t cbp = static_cast<std::uint32_t>(tex0 >> 37) & 0x3FFFu;
    bool skip = false;
    switch (cld) {
    case 0: skip = true; break;
    case 1: break;
    case 2: clut_cbp_[0] = cbp; break;
    case 3: clut_cbp_[1] = cbp; break;
    case 4:
        if (clut_cbp_[0] == cbp) skip = true;
        clut_cbp_[0] = cbp;
        break;
    case 5:
        if (clut_cbp_[1] == cbp) skip = true;
        clut_cbp_[1] = cbp;
        break;
    default: skip = true; break;
    }
    if (skip) return;

    const std::uint32_t psm = static_cast<std::uint32_t>(tex0 >> 20) & 0x3Fu;
    const std::uint32_t cpsm = static_cast<std::uint32_t>(tex0 >> 51) & 0xFu;
    const std::uint32_t csm = static_cast<std::uint32_t>(tex0 >> 55) & 1u;
    const std::uint32_t csa = static_cast<std::uint32_t>(tex0 >> 56) & 0x1Fu;
    const bool eight = (psm == PSMT8 || psm == PSMT8H);
    const std::uint32_t count = eight ? 256u : 16u;
    const std::uint32_t rpsm = (cpsm == 0u) ? PSMCT32 : cpsm;

    if (csm == 1u) {
        // CSM2 linear CLUT
        const std::uint32_t cbw = std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(texclut) & 0x3Fu);
        const std::uint32_t cou = (static_cast<std::uint32_t>(texclut >> 6) & 0x3Fu) * 16u;
        const std::uint32_t cov = static_cast<std::uint32_t>(texclut >> 12) & 0x3FFu;
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint32_t c = read_pixel(rpsm, cbp, cbw, cou + i, cov);
            const std::uint32_t slot = eight ? i : (((csa & 15u) * 16u + i) & 255u);
            clut_[slot] = c;
        }
    } else {
        // CSM1 standard 16x16 / 8x2 tiled CLUT
        for (std::uint32_t i = 0; i < count; ++i) {
            std::uint32_t x = 0, y = 0;
            if (eight) {
                // CSM1 256-entry block layout: bits [4:3] swapped in index
                const std::uint32_t idx = (i & ~0x18u) | ((i & 0x08u) << 1) | ((i & 0x10u) >> 1);
                x = idx & 15u;
                y = idx >> 4;
            } else {
                x = i & 7u;
                y = i >> 3;
            }
            const std::uint32_t c = read_pixel(rpsm, cbp, 1u, x, y);
            const std::uint32_t slot = eight ? i : (((csa & 15u) * 16u + i) & 255u);
            clut_[slot] = c;
        }
    }
    ++clut_gen_;
}

std::uint32_t GsVram::expand_rgba16(std::uint16_t c, std::uint64_t texa) {
    const std::uint32_t r = ((c >> 0) & 31u) << 3;
    const std::uint32_t g = ((c >> 5) & 31u) << 3;
    const std::uint32_t b = ((c >> 10) & 31u) << 3;
    const std::uint32_t ta0 = static_cast<std::uint32_t>(texa) & 0xFFu;
    const bool aem = ((texa >> 15) & 1u) != 0u;
    const std::uint32_t ta1 = static_cast<std::uint32_t>(texa >> 32) & 0xFFu;
    std::uint32_t a = (c & 0x8000u) ? ta1 : ta0;
    if (aem && (c & 0x7FFFu) == 0u) a = 0u;
    return r | (g << 8) | (b << 16) | (a << 24);
}

std::uint64_t GsVram::region_version(std::uint32_t bp, std::uint32_t bw, std::uint32_t psm,
                                     std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) const {
    std::uint32_t first = 0, last = 0;
    page_range(bp, bw, psm, x, y, w, h, first, last);
    std::uint64_t ver = 0xCBF29CE484222325ull;
    auto fold = [&](std::uint32_t p) {
        ver ^= page_gen_[p];
        ver *= 0x100000001B3ull;
    };
    if (first <= last) {
        for (std::uint32_t p = first; p <= last; ++p) fold(p);
    } else {
        for (std::uint32_t p = first; p < kVramPages; ++p) fold(p);
        for (std::uint32_t p = 0; p <= last; ++p) fold(p);
    }
    return ver;
}

std::uint64_t GsVram::max_page_gen(std::uint32_t bp, std::uint32_t bw, std::uint32_t psm,
                                   std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) const {
    std::uint32_t first = 0, last = 0;
    page_range(bp, bw, psm, x, y, w, h, first, last);
    std::uint64_t mx = 0;
    if (first <= last) {
        for (std::uint32_t p = first; p <= last; ++p) mx = std::max(mx, page_gen_[p]);
    } else {
        for (std::uint32_t p = first; p < kVramPages; ++p) mx = std::max(mx, page_gen_[p]);
        for (std::uint32_t p = 0; p <= last; ++p) mx = std::max(mx, page_gen_[p]);
    }
    return mx;
}

std::uint64_t GsVram::clut_hash(std::uint64_t tex0) const {
    const std::uint32_t psm = static_cast<std::uint32_t>(tex0 >> 20) & 0x3Fu;
    const bool pal8 = (psm == PSMT8 || psm == PSMT8H);
    const bool pal4 = (psm == PSMT4 || psm == PSMT4HL || psm == PSMT4HH);
    if (!pal8 && !pal4) return 0ull;
    const std::uint32_t cpsm = static_cast<std::uint32_t>(tex0 >> 51) & 0xFu;
    const std::uint32_t csa = static_cast<std::uint32_t>(tex0 >> 56) & 0x1Fu;
    const std::uint32_t base = pal4 ? ((csa & 15u) * 16u) : 0u;
    const std::uint32_t n = pal4 ? 16u : 256u;
    std::uint64_t h = 0xCBF29CE484222325ull ^ cpsm;
    for (std::uint32_t i = 0; i < n; ++i) {
        h ^= clut_[(base + i) & 255u];
        h *= 0x100000001B3ull;
    }
    return h ? h : 1ull;
}

std::uint64_t GsVram::texture_version(std::uint64_t tex0) const {
    const std::uint32_t tbp = static_cast<std::uint32_t>(tex0) & 0x3FFFu;
    const std::uint32_t tbw = std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(tex0 >> 14) & 0x3Fu);
    const std::uint32_t psm = static_cast<std::uint32_t>(tex0 >> 20) & 0x3Fu;
    const std::uint32_t tw = 1u << std::min<std::uint32_t>(10u, static_cast<std::uint32_t>(tex0 >> 26) & 0xFu);
    const std::uint32_t th = 1u << std::min<std::uint32_t>(10u, static_cast<std::uint32_t>(tex0 >> 30) & 0xFu);
    std::uint64_t ver = region_version(tbp, tbw, psm, 0, 0, tw, th);
    const std::uint64_t ch = clut_hash(tex0);
    if (ch) {
        ver ^= ch;
        ver *= 0x100000001B3ull;
    }
    return ver;
}

void GsVram::decode_texture(std::uint64_t tex0, std::uint64_t texa, std::uint32_t& out_w, std::uint32_t& out_h,
                            std::vector<std::uint32_t>& out_rgba) const {
    const std::uint32_t tbp = static_cast<std::uint32_t>(tex0) & 0x3FFFu;
    const std::uint32_t tbw = std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(tex0 >> 14) & 0x3Fu);
    const std::uint32_t psm = static_cast<std::uint32_t>(tex0 >> 20) & 0x3Fu;
    const std::uint32_t tw = 1u << std::min<std::uint32_t>(10u, static_cast<std::uint32_t>(tex0 >> 26) & 0xFu);
    const std::uint32_t th = 1u << std::min<std::uint32_t>(10u, static_cast<std::uint32_t>(tex0 >> 30) & 0xFu);
    const std::uint32_t cpsm = static_cast<std::uint32_t>(tex0 >> 51) & 0xFu;
    const std::uint32_t csa = static_cast<std::uint32_t>(tex0 >> 56) & 0x1Fu;
    const std::uint32_t ta0 = static_cast<std::uint32_t>(texa) & 0xFFu;
    const bool aem = ((texa >> 15) & 1u) != 0u;

    out_w = tw;
    out_h = th;
    out_rgba.resize(std::size_t(tw) * th);

    const bool pal8 = (psm == PSMT8 || psm == PSMT8H);
    const bool pal4 = (psm == PSMT4 || psm == PSMT4HL || psm == PSMT4HH);

    if (pal8 || pal4) {
        std::uint32_t pal[256];
        const std::uint32_t base = pal4 ? ((csa & 15u) * 16u) : 0u;
        const std::uint32_t n = pal4 ? 16u : 256u;
        for (std::uint32_t i = 0; i < n; ++i) {
            const std::uint32_t raw = clut_[(base + i) & 255u];
            if (cpsm == PSMCT16 || cpsm == PSMCT16S) {
                pal[i] = expand_rgba16(static_cast<std::uint16_t>(raw), texa);
            } else {
                pal[i] = raw;
            }
        }
        for (std::uint32_t y = 0; y < th; ++y) {
            std::uint32_t* dst = out_rgba.data() + std::size_t(y) * tw;
            for (std::uint32_t x = 0; x < tw; ++x) {
                const std::uint32_t idx = read_pixel(psm, tbp, tbw, x, y);
                dst[x] = pal[idx & (n - 1u)];
            }
        }
        return;
    }

    if (psm == PSMCT16 || psm == PSMCT16S) {
        for (std::uint32_t y = 0; y < th; ++y) {
            std::uint32_t* dst = out_rgba.data() + std::size_t(y) * tw;
            for (std::uint32_t x = 0; x < tw; ++x) {
                dst[x] = expand_rgba16(static_cast<std::uint16_t>(read_pixel(psm, tbp, tbw, x, y)), texa);
            }
        }
        return;
    }

    if (psm == PSMCT24) {
        for (std::uint32_t y = 0; y < th; ++y) {
            std::uint32_t* dst = out_rgba.data() + std::size_t(y) * tw;
            for (std::uint32_t x = 0; x < tw; ++x) {
                const std::uint32_t rgb = read_pixel(PSMCT24, tbp, tbw, x, y) & 0xFFFFFFu;
                const std::uint32_t a = (aem && rgb == 0u) ? 0u : ta0;
                dst[x] = rgb | (a << 24);
            }
        }
        return;
    }

    // PSMCT32 (default)
    for (std::uint32_t y = 0; y < th; ++y) {
        std::uint32_t* dst = out_rgba.data() + std::size_t(y) * tw;
        for (std::uint32_t x = 0; x < tw; ++x) {
            dst[x] = read_pixel(PSMCT32, tbp, tbw, x, y);
        }
    }
}

void GsVram::decode_framebuffer(std::uint32_t bp, std::uint32_t bw, std::uint32_t psm,
                                std::uint32_t x0, std::uint32_t y0, std::uint32_t w, std::uint32_t h,
                                std::vector<std::uint32_t>& out_rgba) const {
    out_rgba.resize(std::size_t(w) * h);
    const std::uint32_t eff_bw = std::max<std::uint32_t>(1u, bw);
    for (std::uint32_t y = 0; y < h; ++y) {
        std::uint32_t* dst = out_rgba.data() + std::size_t(y) * w;
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint32_t raw = read_pixel(psm, bp, eff_bw, x0 + x, y0 + y);
            if (psm == PSMCT16 || psm == PSMCT16S) {
                const std::uint32_t r = ((raw >> 0) & 31u) << 3;
                const std::uint32_t g = ((raw >> 5) & 31u) << 3;
                const std::uint32_t b = ((raw >> 10) & 31u) << 3;
                dst[x] = r | (g << 8) | (b << 16) | 0xFF000000u;
            } else {
                dst[x] = (raw & 0xFFFFFFu) | 0xFF000000u;
            }
        }
    }
}

}  // namespace ps2::gs::vk_native
