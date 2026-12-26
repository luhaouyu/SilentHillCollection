#include "vk_gs_gif.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ps2::gs::vk_native {

namespace {

inline float bits_to_float(std::uint32_t u) {
    float f = 0.0f;
    std::memcpy(&f, &u, 4);
    return f;
}

inline std::uint32_t z_bits_for_psm(std::uint32_t zpsm) {
    switch (zpsm & 0x3Fu) {
    case PSMZ16:
    case PSMZ16S:
        return 16u;
    case PSMZ24:
        return 24u;
    default:
        return 32u;
    }
}

}  // namespace

GsGifParser::GsGifParser(GsVram& vram) : vram_(vram) {
    reset();
}

void GsGifParser::reset() {
    st_ = {};
    st_.prmodecont = 1;
    st_.q = 1.0f;
    st_.ctx[0].frame = (10ull << 16);  // default 640px wide
    st_.ctx[1].frame = (10ull << 16);
    st_.ctx[0].scissor = (639ull << 16) | (447ull << 48);
    st_.ctx[1].scissor = (639ull << 16) | (447ull << 48);
    st_.ctx[0].test = (1ull << 16) | (1ull << 17);  // ZTE=1, ZTST=ALWAYS
    st_.ctx[1].test = (1ull << 16) | (1ull << 17);
    for (auto& p : paths_) p = {};
    current_.vertices.clear();
    has_current_ = false;
    total_prims_ = 0;
}

void GsGifParser::flush(const BatchSink& sink) {
    if (has_current_ && !current_.vertices.empty() && sink) {
        sink(current_);
    }
    current_.vertices.clear();
    has_current_ = false;
}

void GsGifParser::gif_reset(const BatchSink& sink) {
    flush(sink);
    for (auto& p : paths_) p = {};
}

void GsGifParser::end_packet(int path, const BatchSink& /*sink*/) {
    if (path >= 0 && path < 4) {
        paths_[path].active = false;
    }
    // Keep batching consecutive VU1 packets that share identical GS state (cuts draw calls 3-4x on mobile!)
}

void GsGifParser::load_state(const State& state, const Extras& extras) {
    st_ = state;
    if (extras.clut) {
        std::memcpy(vram_.clut(), state.clut, sizeof(state.clut));
        vram_.set_clut_cbp(0, extras.clut_cbp[0]);
        vram_.set_clut_cbp(1, extras.clut_cbp[1]);
    }
    if (extras.transfer) {
        vram_.start_transfer(st_.bitbltbuf, st_.trxpos, st_.trxreg, st_.trxdir);
        auto& xf = vram_.transfer();
        xf.cur_x = extras.x;
        xf.cur_y = extras.y;
        xf.part_bytes = extras.part_bytes;
        std::memcpy(xf.part, extras.part, 4);
    }
}

void GsGifParser::save_state(State& state, Extras& extras) const {
    state = st_;
    std::memcpy(state.clut, vram_.clut(), sizeof(state.clut));
    extras.clut = true;
    extras.clut_cbp[0] = vram_.clut_cbp(0);
    extras.clut_cbp[1] = vram_.clut_cbp(1);
    const auto& xf = vram_.transfer();
    extras.transfer = xf.active;
    extras.x = xf.cur_x;
    extras.y = xf.cur_y;
    extras.part_bytes = xf.part_bytes;
    std::memcpy(extras.part, xf.part, 4);
}

void GsGifParser::load_paths(const PathState (&paths)[4]) {
    for (int i = 0; i < 4; ++i) {
        const std::uint64_t lo = paths[i].tag[0];
        const std::uint64_t hi = paths[i].tag[1];
        const std::uint32_t nloop = static_cast<std::uint32_t>(lo & 0x7FFFu);
        paths_[i].active = (nloop != 0u);
        paths_[i].nloop = nloop;
        paths_[i].flg = static_cast<std::uint32_t>((lo >> 58) & 3u);
        std::uint32_t nreg = static_cast<std::uint32_t>((lo >> 60) & 0xFu);
        paths_[i].nreg = (nreg == 0u) ? 16u : nreg;
        paths_[i].cur_reg = paths[i].reg;
        paths_[i].regs = hi;
    }
}

void GsGifParser::transfer(int path, const std::uint8_t* data, std::uint32_t qwc, const BatchSink& sink) {
    if (path < 0 || path >= 4 || !data || !qwc) return;
    PathCtx& p = paths_[path];
    std::uint32_t idx = 0;

    while (idx < qwc) {
        if (!p.active) {
            std::uint64_t lo = 0, hi = 0;
            std::memcpy(&lo, data + std::size_t(idx) * 16u, 8);
            std::memcpy(&hi, data + std::size_t(idx) * 16u + 8u, 8);
            ++idx;

            p.nloop = static_cast<std::uint32_t>(lo & 0x7FFFu);
            const bool pre = ((lo >> 46) & 1u) != 0u;
            const std::uint32_t prim = static_cast<std::uint32_t>((lo >> 47) & 0x7FFu);
            p.flg = static_cast<std::uint32_t>((lo >> 58) & 3u);
            const std::uint32_t nreg = static_cast<std::uint32_t>((lo >> 60) & 0xFu);
            p.nreg = (nreg == 0u) ? 16u : nreg;
            p.regs = hi;
            p.cur_reg = 0;

            if (p.flg == 0u && pre) {
                write_reg(0x00u, prim, sink);
            }
            p.active = (p.nloop > 0u);
            continue;
        }

        if (p.flg == 2u || p.flg == 3u) {
            // IMAGE mode: stream raw quadwords into VRAM transfer engine
            const std::uint32_t take = std::min(p.nloop, qwc - idx);
            vram_.write_image(data + std::size_t(idx) * 16u, take);
            idx += take;
            p.nloop -= take;
            if (p.nloop == 0u) p.active = false;
            continue;
        }

        if (p.flg == 0u) {
            // PACKED mode: 1 quadword per register
            const std::uint32_t reg = static_cast<std::uint32_t>((p.regs >> (p.cur_reg * 4u)) & 0xFu);
            handle_packed(reg, data + std::size_t(idx) * 16u, sink);
            ++idx;
            if (++p.cur_reg >= p.nreg) {
                p.cur_reg = 0;
                if (--p.nloop == 0u) p.active = false;
            }
            continue;
        }

        // REGLIST mode (FLG == 1): 2 x 64-bit register writes per quadword
        std::uint64_t q[2];
        std::memcpy(q, data + std::size_t(idx) * 16u, 16);
        ++idx;
        for (int half = 0; half < 2 && p.active; ++half) {
            const std::uint32_t reg = static_cast<std::uint32_t>((p.regs >> (p.cur_reg * 4u)) & 0xFu);
            handle_reglist(reg, q[half], sink);
            if (++p.cur_reg >= p.nreg) {
                p.cur_reg = 0;
                if (--p.nloop == 0u) p.active = false;
            }
        }
    }
}

void GsGifParser::handle_packed(std::uint32_t reg, const std::uint8_t* qword, const BatchSink& sink) {
    std::uint32_t w[4];
    std::memcpy(w, qword, 16);
    std::uint64_t lo = 0, hi = 0;
    std::memcpy(&lo, qword, 8);
    std::memcpy(&hi, qword + 8, 8);

    switch (reg) {
    case 0x00:  // PRIM
        write_reg(0x00u, lo, sink);
        break;
    case 0x01: {  // RGBAQ
        const std::uint64_t rgba = (w[0] & 0xFFu) | ((w[1] & 0xFFu) << 8) | ((w[2] & 0xFFu) << 16) |
                                   ((w[3] & 0xFFu) << 24);
        st_.rgbaq = rgba | (static_cast<std::uint64_t>(st_.rgbaq >> 32) << 32);
        // Packed RGBAQ latches Q from the ST register's cached st_.q
        std::uint32_t qb = 0;
        std::memcpy(&qb, &st_.q, 4);
        st_.rgbaq = rgba | (static_cast<std::uint64_t>(qb) << 32);
        break;
    }
    case 0x02:  // ST
        st_.st = lo;
        st_.q = bits_to_float(w[2]);
        break;
    case 0x03:  // UV
        st_.uv = (w[0] & 0x3FFFu) | (static_cast<std::uint64_t>(w[1] & 0x3FFFu) << 16);
        break;
    case 0x04: {  // XYZF2
        const std::uint32_t x = w[0] & 0xFFFFu;
        const std::uint32_t y = w[1] & 0xFFFFu;
        const std::uint32_t z = (w[2] >> 4) & 0xFFFFFFu;
        const std::uint8_t f = static_cast<std::uint8_t>((w[3] >> 4) & 0xFFu);
        const bool adc = ((w[3] >> 15) & 1u) != 0u;
        push_vertex(x, y, z, f, !adc, sink);
        break;
    }
    case 0x05: {  // XYZ2
        const std::uint32_t x = w[0] & 0xFFFFu;
        const std::uint32_t y = w[1] & 0xFFFFu;
        const std::uint32_t z = w[2];
        const bool adc = ((w[3] >> 15) & 1u) != 0u;
        const std::uint8_t f = static_cast<std::uint8_t>((st_.fog >> 56) & 0xFFu);
        push_vertex(x, y, z, f, !adc, sink);
        break;
    }
    case 0x06:  // TEX0_1
        write_reg(0x06u, lo, sink);
        break;
    case 0x07:  // TEX0_2
        write_reg(0x07u, lo, sink);
        break;
    case 0x08:  // CLAMP_1
        write_reg(0x08u, lo, sink);
        break;
    case 0x09:  // CLAMP_2
        write_reg(0x09u, lo, sink);
        break;
    case 0x0A:  // FOG
        st_.fog = static_cast<std::uint64_t>((w[3] >> 4) & 0xFFu) << 56;
        break;
    case 0x0C: {  // XYZF3 (no kick)
        const std::uint32_t x = w[0] & 0xFFFFu;
        const std::uint32_t y = w[1] & 0xFFFFu;
        const std::uint32_t z = (w[2] >> 4) & 0xFFFFFFu;
        const std::uint8_t f = static_cast<std::uint8_t>((w[3] >> 4) & 0xFFu);
        push_vertex(x, y, z, f, false, sink);
        break;
    }
    case 0x0D: {  // XYZ3 (no kick)
        const std::uint32_t x = w[0] & 0xFFFFu;
        const std::uint32_t y = w[1] & 0xFFFFu;
        const std::uint32_t z = w[2];
        const std::uint8_t f = static_cast<std::uint8_t>((st_.fog >> 56) & 0xFFu);
        push_vertex(x, y, z, f, false, sink);
        break;
    }
    case 0x0E: {  // A+D
        const std::uint32_t addr = static_cast<std::uint32_t>(hi & 0xFFu);
        write_reg(addr, lo, sink);
        break;
    }
    case 0x0F:  // NOP
    default:
        break;
    }
}

void GsGifParser::handle_reglist(std::uint32_t reg, std::uint64_t val, const BatchSink& sink) {
    if (reg == 0x0Eu || reg == 0x0Fu) return;
    write_reg(reg, val, sink);
}

void GsGifParser::write_reg(std::uint32_t reg, std::uint64_t value, const BatchSink& sink) {
    switch (reg) {
    case 0x00:  // PRIM
        st_.prim = value;
        st_.count = 0;
        break;
    case 0x01:  // RGBAQ
        st_.rgbaq = value;
        break;
    case 0x02:  // ST
        st_.st = value;
        break;
    case 0x03:  // UV
        st_.uv = value;
        break;
    case 0x04:  // XYZF2
        push_vertex(static_cast<std::uint32_t>(value & 0xFFFFu),
                    static_cast<std::uint32_t>((value >> 16) & 0xFFFFu),
                    static_cast<std::uint32_t>((value >> 32) & 0xFFFFFFu),
                    static_cast<std::uint8_t>((value >> 56) & 0xFFu), true, sink);
        break;
    case 0x05:  // XYZ2
        push_vertex(static_cast<std::uint32_t>(value & 0xFFFFu),
                    static_cast<std::uint32_t>((value >> 16) & 0xFFFFu),
                    static_cast<std::uint32_t>(value >> 32),
                    static_cast<std::uint8_t>((st_.fog >> 56) & 0xFFu), true, sink);
        break;
    case 0x06:  // TEX0_1
        st_.ctx[0].tex0 = value;
        vram_.load_clut(value, st_.texclut);
        break;
    case 0x07:  // TEX0_2
        st_.ctx[1].tex0 = value;
        vram_.load_clut(value, st_.texclut);
        break;
    case 0x08: st_.ctx[0].clamp = value; break;
    case 0x09: st_.ctx[1].clamp = value; break;
    case 0x0A: st_.fog = value; break;
    case 0x0C:  // XYZF3
        push_vertex(static_cast<std::uint32_t>(value & 0xFFFFu),
                    static_cast<std::uint32_t>((value >> 16) & 0xFFFFu),
                    static_cast<std::uint32_t>((value >> 32) & 0xFFFFFFu),
                    static_cast<std::uint8_t>((value >> 56) & 0xFFu), false, sink);
        break;
    case 0x0D:  // XYZ3
        push_vertex(static_cast<std::uint32_t>(value & 0xFFFFu),
                    static_cast<std::uint32_t>((value >> 16) & 0xFFFFu),
                    static_cast<std::uint32_t>(value >> 32),
                    static_cast<std::uint8_t>((st_.fog >> 56) & 0xFFu), false, sink);
        break;
    case 0x14: st_.ctx[0].tex1 = value; break;
    case 0x15: st_.ctx[1].tex1 = value; break;
    case 0x16: {  // TEX2_1 (updates PSM + CLUT fields of TEX0_1)
        const std::uint64_t mask = (0x3Full << 20) | (0x7FFFFFFull << 37);
        st_.ctx[0].tex0 = (st_.ctx[0].tex0 & ~mask) | (value & mask);
        st_.ctx[0].tex2 = value;
        vram_.load_clut(st_.ctx[0].tex0, st_.texclut);
        break;
    }
    case 0x17: {  // TEX2_2
        const std::uint64_t mask = (0x3Full << 20) | (0x7FFFFFFull << 37);
        st_.ctx[1].tex0 = (st_.ctx[1].tex0 & ~mask) | (value & mask);
        st_.ctx[1].tex2 = value;
        vram_.load_clut(st_.ctx[1].tex0, st_.texclut);
        break;
    }
    case 0x18: st_.ctx[0].xyoffset = value; break;
    case 0x19: st_.ctx[1].xyoffset = value; break;
    case 0x1A: st_.prmodecont = value; break;
    case 0x1B: st_.prmode = value; break;
    case 0x1C: st_.texclut = value; break;
    case 0x22: st_.scanmsk = value; break;
    case 0x34: st_.ctx[0].miptbp1 = value; break;
    case 0x35: st_.ctx[1].miptbp1 = value; break;
    case 0x36: st_.ctx[0].miptbp2 = value; break;
    case 0x37: st_.ctx[1].miptbp2 = value; break;
    case 0x3B: st_.texa = value; break;
    case 0x3D: st_.fogcol = value; break;
    case 0x3F:  // TEXFLUSH
        break;
    case 0x40: st_.ctx[0].scissor = value; break;
    case 0x41: st_.ctx[1].scissor = value; break;
    case 0x42: st_.ctx[0].alpha = value; break;
    case 0x43: st_.ctx[1].alpha = value; break;
    case 0x44: st_.dimx = value; break;
    case 0x45: st_.dthe = value; break;
    case 0x46: st_.colclamp = value; break;
    case 0x47: st_.ctx[0].test = value; break;
    case 0x48: st_.ctx[1].test = value; break;
    case 0x49: st_.pabe = value; break;
    case 0x4A: st_.ctx[0].fba = value; break;
    case 0x4B: st_.ctx[1].fba = value; break;
    case 0x4C: st_.ctx[0].frame = value; break;
    case 0x4D: st_.ctx[1].frame = value; break;
    case 0x4E: st_.ctx[0].zbuf = value; break;
    case 0x4F: st_.ctx[1].zbuf = value; break;
    case 0x50: st_.bitbltbuf = value; break;
    case 0x51: st_.trxpos = value; break;
    case 0x52: st_.trxreg = value; break;
    case 0x53:  // TRXDIR
        flush(sink);
        st_.trxdir = value;
        vram_.start_transfer(st_.bitbltbuf, st_.trxpos, st_.trxreg, value);
        break;
    case 0x54:  // HWREG
        vram_.write_hwreg(value);
        break;
    default:
        break;
    }
}

void GsGifParser::push_vertex(std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint8_t f,
                              bool kick, const BatchSink& sink) {
    Vertex v{};
    v.x = x;
    v.y = y;
    v.z = z;
    v.r = static_cast<std::uint8_t>(st_.rgbaq & 0xFFu);
    v.g = static_cast<std::uint8_t>((st_.rgbaq >> 8) & 0xFFu);
    v.b = static_cast<std::uint8_t>((st_.rgbaq >> 16) & 0xFFu);
    v.a = static_cast<std::uint8_t>((st_.rgbaq >> 24) & 0xFFu);
    v.q = bits_to_float(static_cast<std::uint32_t>(st_.rgbaq >> 32));
    v.s = bits_to_float(static_cast<std::uint32_t>(st_.st & 0xFFFFFFFFu));
    v.t = bits_to_float(static_cast<std::uint32_t>(st_.st >> 32));
    v.u = static_cast<std::uint32_t>(st_.uv & 0x3FFFu);
    v.v = static_cast<std::uint32_t>((st_.uv >> 16) & 0x3FFFu);
    v.f = f;

    const std::uint32_t ptype = static_cast<std::uint32_t>(st_.prim & 7u);
    if (ptype == 0u) {
        // POINT
        st_.queue[0] = v;
        st_.count = 1;
        if (kick) kick_primitive(sink);
        st_.count = 0;
    } else if (ptype == 1u || ptype == 6u) {
        // LINE / SPRITE (2 vertices, non-strip)
        if (st_.count < 2) {
            st_.queue[st_.count++] = v;
        } else {
            st_.queue[0] = v;
            st_.count = 1;
        }
        if (st_.count == 2) {
            if (kick) kick_primitive(sink);
            st_.count = 0;
        }
    } else if (ptype == 2u) {
        // LINESTRIP
        if (st_.count < 2) {
            st_.queue[st_.count++] = v;
        } else {
            st_.queue[0] = st_.queue[1];
            st_.queue[1] = v;
        }
        if (st_.count == 2 && kick) kick_primitive(sink);
    } else if (ptype == 3u) {
        // TRIANGLE
        if (st_.count < 3) {
            st_.queue[st_.count++] = v;
        } else {
            st_.queue[0] = v;
            st_.count = 1;
        }
        if (st_.count == 3) {
            if (kick) kick_primitive(sink);
            st_.count = 0;
        }
    } else if (ptype == 4u) {
        // TRISTRIP
        if (st_.count < 3) {
            st_.queue[st_.count++] = v;
        } else {
            st_.queue[0] = st_.queue[1];
            st_.queue[1] = st_.queue[2];
            st_.queue[2] = v;
        }
        if (st_.count == 3 && kick) kick_primitive(sink);
    } else if (ptype == 5u) {
        // TRIFAN
        if (st_.count < 3) {
            st_.queue[st_.count++] = v;
        } else {
            st_.queue[1] = st_.queue[2];
            st_.queue[2] = v;
        }
        if (st_.count == 3 && kick) kick_primitive(sink);
    }
}

GsDrawKey GsGifParser::build_draw_key() const {
    const std::uint64_t mode = (st_.prmodecont & 1u) ? st_.prim : st_.prmode;
    const int cidx = ((mode >> 9) & 1u) ? 1 : 0;
    const Context& c = st_.ctx[cidx];

    GsDrawKey k{};
    k.fbp = static_cast<std::uint32_t>(c.frame & 0x1FFu);
    k.fbw = std::max<std::uint32_t>(1u, static_cast<std::uint32_t>((c.frame >> 16) & 0x3Fu));
    k.fpsm = static_cast<std::uint32_t>((c.frame >> 24) & 0x3Fu);
    k.fbmsk = static_cast<std::uint32_t>(c.frame >> 32);
    k.zbp = static_cast<std::uint32_t>(c.zbuf & 0x1FFu);
    k.zpsm = static_cast<std::uint32_t>((c.zbuf >> 24) & 0xFu) | 0x30u;
    k.zmsk = ((c.zbuf >> 32) & 1u) != 0u;

    const std::uint32_t ptype = static_cast<std::uint32_t>(st_.prim & 7u);
    k.prim_topo = (ptype == 0u) ? 2u : ((ptype == 1u || ptype == 2u) ? 1u : 0u);
    k.iip = ((mode >> 3) & 1u) != 0u;
    k.tme = ((mode >> 4) & 1u) != 0u;
    k.fge = ((mode >> 5) & 1u) != 0u;
    k.abe = ((mode >> 6) & 1u) != 0u;
    k.fba = (c.fba & 1u) != 0u;

    k.tex0 = k.tme ? c.tex0 : 0ull;
    k.tex1 = k.tme ? c.tex1 : 0ull;
    k.clamp = k.tme ? c.clamp : 0ull;
    k.texa = k.tme ? st_.texa : 0ull;
    k.alpha = k.abe ? c.alpha : 0ull;
    k.test = c.test;
    k.scissor = c.scissor;
    k.fogcol = k.fge ? st_.fogcol : 0ull;
    return k;
}

GsGpuVertex GsGifParser::make_gpu_vertex(const Vertex& v, std::uint32_t rtw, std::uint32_t rth,
                                         std::uint32_t tw, std::uint32_t th, bool fst,
                                         bool use_flat_color, const Vertex& flat_src) const {
    const std::uint64_t mode = (st_.prmodecont & 1u) ? st_.prim : st_.prmode;
    const Context& c = st_.ctx[((mode >> 9) & 1u) ? 1 : 0];
    const float ox = float(static_cast<std::uint32_t>(c.xyoffset & 0xFFFFu)) * (1.0f / 16.0f);
    const float oy = float(static_cast<std::uint32_t>((c.xyoffset >> 32) & 0xFFFFu)) * (1.0f / 16.0f);

    const float px = float(v.x) * (1.0f / 16.0f) - ox;
    const float py = float(v.y) * (1.0f / 16.0f) - oy;
    const float ndc_x = (px / float(rtw)) * 2.0f - 1.0f;
    const float ndc_y = (py / float(rth)) * 2.0f - 1.0f;

    // PS2 depth: larger Z = closer (GEQUAL/GREATER). Normalize [0..maxZ] -> [0..1] (Vulkan depth 1.0 = near, 0.0 = far)
    const std::uint32_t zbits = z_bits_for_psm(static_cast<std::uint32_t>((c.zbuf >> 24) & 0xFu) | 0x30u);
    const double zmax = (zbits == 16u) ? 65535.0 : ((zbits == 24u) ? 16777215.0 : 4294967295.0);
    const float ndc_z = static_cast<float>(std::clamp(double(v.z) / zmax, 0.0, 1.0));

    const Vertex& col = use_flat_color ? flat_src : v;
    GsGpuVertex out{};
    out.x = ndc_x;
    out.y = ndc_y;
    out.z = ndc_z;
    out.fog = float(v.f) * (1.0f / 255.0f);
    // PS2 GS color: textured MODULATE uses 128 == 1.0x; untextured uses 255 == 1.0x (avoid 2x overbright whiteout!)
    const bool tme = ((mode >> 4) & 1u) != 0u;
    const float cscale = tme ? (1.0f / 128.0f) : (1.0f / 255.0f);
    out.r = float(col.r) * cscale;
    out.g = float(col.g) * cscale;
    out.b = float(col.b) * cscale;
    out.a = float(col.a) * (1.0f / 128.0f);

    if (fst) {
        out.u = (float(v.u) * (1.0f / 16.0f)) / float(tw);
        out.v = (float(v.v) * (1.0f / 16.0f)) / float(th);
        out.q = 1.0f;
        out.uv_flag = 1.0f;
    } else {
        out.u = v.s;
        out.v = v.t;
        out.q = (std::fabs(v.q) > 1e-7f) ? v.q : 1.0f;
        out.uv_flag = 0.0f;
    }
    return out;
}

void GsGifParser::kick_primitive(const BatchSink& sink) {
    const std::uint64_t mode = (st_.prmodecont & 1u) ? st_.prim : st_.prmode;
    const Context& c = st_.ctx[((mode >> 9) & 1u) ? 1 : 0];
    const bool fst = ((mode >> 8) & 1u) != 0u;
    const std::uint32_t ptype = static_cast<std::uint32_t>(st_.prim & 7u);

    const GsDrawKey key = build_draw_key();
    if (!has_current_ || !(current_.key == key) || current_.vertices.size() >= 24576u) {
        flush(sink);
        current_.key = key;
        has_current_ = true;
    }

    // Logical RT coordinate space: FBW * 64 wide, scissor height (rounded up to at least 448 or scissor max)
    const std::uint32_t rtw = std::clamp<std::uint32_t>(key.fbw * 64u, 64u, 1024u);
    const std::uint32_t scy1 = static_cast<std::uint32_t>((key.scissor >> 48) & 0x7FFu) + 1u;
    const std::uint32_t rth = std::clamp<std::uint32_t>(std::max<std::uint32_t>(scy1, 448u), 64u, 1024u);
    const std::uint32_t tw = 1u << std::min<std::uint32_t>(10u, static_cast<std::uint32_t>(c.tex0 >> 26) & 0xFu);
    const std::uint32_t th = 1u << std::min<std::uint32_t>(10u, static_cast<std::uint32_t>(c.tex0 >> 30) & 0xFu);
    const bool flat = !key.iip;

    ++total_prims_;

    if (ptype == 6u) {
        // SPRITE: expand 2 corner vertices (queue[0], queue[1]) into 2 screen-aligned triangles (6 verts)
        // PS2 spec: sprite uses queue[1]'s Z, RGBA, and F!
        Vertex v00 = st_.queue[0];
        Vertex v11 = st_.queue[1];
        v00.z = v11.z;
        v00.f = v11.f;
        v00.r = v11.r;
        v00.g = v11.g;
        v00.b = v11.b;
        v00.a = v11.a;

        Vertex v10 = v11;
        v10.y = v00.y;
        v10.t = v00.t;
        v10.v = v00.v;

        Vertex v01 = v00;
        v01.y = v11.y;
        v01.t = v11.t;
        v01.v = v11.v;

        const GsGpuVertex g00 = make_gpu_vertex(v00, rtw, rth, tw, th, fst, true, v11);
        const GsGpuVertex g10 = make_gpu_vertex(v10, rtw, rth, tw, th, fst, true, v11);
        const GsGpuVertex g01 = make_gpu_vertex(v01, rtw, rth, tw, th, fst, true, v11);
        const GsGpuVertex g11 = make_gpu_vertex(v11, rtw, rth, tw, th, fst, true, v11);
        current_.vertices.push_back(g00);
        current_.vertices.push_back(g10);
        current_.vertices.push_back(g01);
        current_.vertices.push_back(g10);
        current_.vertices.push_back(g11);
        current_.vertices.push_back(g01);
    } else if (ptype == 3u || ptype == 4u || ptype == 5u) {
        // TRIANGLE / TRISTRIP / TRIFAN -> 3 vertices
        const Vertex& fsrc = st_.queue[2];
        current_.vertices.push_back(make_gpu_vertex(st_.queue[0], rtw, rth, tw, th, fst, flat, fsrc));
        current_.vertices.push_back(make_gpu_vertex(st_.queue[1], rtw, rth, tw, th, fst, flat, fsrc));
        current_.vertices.push_back(make_gpu_vertex(st_.queue[2], rtw, rth, tw, th, fst, flat, fsrc));
    } else if (ptype == 1u || ptype == 2u) {
        // LINE / LINESTRIP -> 2 vertices
        const Vertex& fsrc = st_.queue[1];
        current_.vertices.push_back(make_gpu_vertex(st_.queue[0], rtw, rth, tw, th, fst, flat, fsrc));
        current_.vertices.push_back(make_gpu_vertex(st_.queue[1], rtw, rth, tw, th, fst, flat, fsrc));
    } else {
        // POINT -> 1 vertex
        current_.vertices.push_back(make_gpu_vertex(st_.queue[0], rtw, rth, tw, th, fst, true, st_.queue[0]));
    }
}

}  // namespace ps2::gs::vk_native
