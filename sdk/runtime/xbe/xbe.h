#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace xbe {

// the header XORs the entry point and kernel thunk address with these
constexpr uint32_t kRetailEntryKey = 0xA8FC57AB;
constexpr uint32_t kDebugEntryKey = 0x94859D4B;
constexpr uint32_t kRetailThunkKey = 0x5B6D40B6;
constexpr uint32_t kDebugThunkKey = 0xEFB1F152;

enum SectionFlags : uint32_t {
    kWritable = 1,
    kPreload = 2,
    kExecutable = 4,
    kInsertedFile = 8,
};

struct Section {
    std::string name;
    uint32_t flags = 0;
    uint32_t va = 0, vsize = 0;
    uint32_t raw = 0, rsize = 0;
};

struct Library {
    std::string name;
    uint16_t major = 0, minor = 0, build = 0, flags = 0;
};

struct Tls {
    uint32_t data_start = 0, data_end = 0, index_addr = 0, callbacks = 0, zero_fill = 0, characteristics = 0;
};

struct PeImport {
    std::string dll;
    std::string name;
    uint16_t ordinal = 0;
    uint32_t iat_va = 0;
};

struct Image {
    std::vector<uint8_t> file;
    uint32_t base = 0, header_size = 0, image_size = 0;
    uint32_t entry = 0, kernel_thunk = 0, tls_addr = 0;
    uint32_t stack_commit = 0, heap_reserve = 0, heap_commit = 0;
    uint32_t cert = 0, title_id = 0, init_flags = 0;
    bool debug = false;
    bool is_pe = false;
    std::vector<Section> sections;
    std::vector<Library> libraries;
    std::vector<PeImport> pe_imports;
    Tls tls;

    uint32_t U32(uint32_t off) const {
        uint32_t v;
        std::memcpy(&v, file.data() + off, 4);
        return v;
    }

    // file offset for a virtual address, -1 if unmapped or in the zero filled tail
    int64_t Offset(uint32_t va) const {
        if (va >= base && va < base + header_size) return va - base;
        for (auto& s : sections)
            if (va >= s.va && va < s.va + s.rsize) return int64_t(s.raw) + (va - s.va);
        return -1;
    }

    const Section* SectionAt(uint32_t va) const {
        for (auto& s : sections)
            if (va >= s.va && va < s.va + s.vsize) return &s;
        return nullptr;
    }

    bool Read32(uint32_t va, uint32_t& out) const {
        int64_t o = Offset(va);
        if (o < 0 || o + 4 > int64_t(file.size())) return false;
        out = U32(uint32_t(o));
        return true;
    }

    std::string CStr(uint32_t va) const {
        int64_t o = Offset(va);
        if (o < 0) return {};
        std::string s;
        while (size_t(o) < file.size() && file[size_t(o)]) s += char(file[size_t(o++)]);
        return s;
    }

    uint16_t U16(uint32_t off) const {
        uint16_t v;
        std::memcpy(&v, file.data() + off, 2);
        return v;
    }

    bool ParsePe(std::string& error) {
        if (file.size() < 0x100 || file[0] != 'M' || file[1] != 'Z') {
            error = "not a PE32 image";
            return false;
        }
        uint32_t pe = U32(0x3C);
        if (pe + 0xF8 > file.size() || std::memcmp(file.data() + pe, "PE\0\0", 4) != 0) {
            error = "invalid PE signature";
            return false;
        }
        uint16_t machine = U16(pe + 4);
        uint16_t nsec = U16(pe + 6);
        uint16_t opt_sz = U16(pe + 20);
        uint32_t opt = pe + 24;
        if (machine != 0x014Cu || opt + opt_sz > file.size() || U16(opt) != 0x010Bu) {
            error = "unsupported PE architecture (need x86 PE32)";
            return false;
        }
        is_pe = true;
        base = U32(opt + 28);
        entry = base + U32(opt + 16);
        image_size = U32(opt + 56);
        header_size = U32(opt + 60);
        stack_commit = U32(opt + 76);
        heap_reserve = U32(opt + 80);
        heap_commit = U32(opt + 84);
        kernel_thunk = 0;
        title_id = 0x53483350u;  // "SH3P"

        uint32_t sec_off = opt + opt_sz;
        for (uint16_t i = 0; i < nsec && sec_off + (i + 1u) * 40u <= file.size(); ++i) {
            uint32_t o = sec_off + i * 40u;
            Section s;
            char nm[9] = {};
            std::memcpy(nm, file.data() + o, 8);
            s.name = nm;
            s.vsize = U32(o + 8);
            s.va = base + U32(o + 12);
            s.rsize = U32(o + 16);
            s.raw = U32(o + 20);
            uint32_t ch = U32(o + 36);
            s.flags = kPreload;
            if (ch & 0x20000000u) s.flags |= kExecutable;
            if (ch & 0x80000000u) s.flags |= kWritable;
            sections.push_back(s);
        }

        uint32_t ndir = U32(opt + 92);
        // Import directory (entry 1)
        if (ndir > 1) {
            uint32_t imp_rva = U32(opt + 96 + 8);
            if (imp_rva) {
                int64_t io = Offset(base + imp_rva);
                while (io >= 0 && size_t(io) + 20 <= file.size()) {
                    uint32_t oft = U32(uint32_t(io));
                    uint32_t name_rva = U32(uint32_t(io) + 12);
                    uint32_t ft = U32(uint32_t(io) + 16);
                    if (!name_rva || !ft) break;
                    std::string dll = CStr(base + name_rva);
                    uint32_t thunk_rva = oft ? oft : ft;
                    int64_t to = Offset(base + thunk_rva);
                    uint32_t idx = 0;
                    while (to >= 0 && size_t(to) + 4 <= file.size()) {
                        uint32_t val = U32(uint32_t(to));
                        if (!val) break;
                        PeImport imp;
                        imp.dll = dll;
                        imp.iat_va = base + ft + idx * 4u;
                        if (val & 0x80000000u) {
                            imp.ordinal = uint16_t(val & 0xFFFFu);
                        } else {
                            imp.name = CStr(base + val + 2u);
                        }
                        pe_imports.push_back(std::move(imp));
                        to += 4;
                        ++idx;
                    }
                    io += 20;
                }
            }
        }
        // TLS directory (entry 9)
        if (ndir > 9) {
            uint32_t tls_rva = U32(opt + 96 + 9 * 8);
            if (tls_rva) {
                tls_addr = base + tls_rva;
                int64_t o = Offset(tls_addr);
                if (o >= 0 && size_t(o) + 24 <= file.size()) {
                    tls.data_start = U32(uint32_t(o));
                    tls.data_end = U32(uint32_t(o) + 4);
                    tls.index_addr = U32(uint32_t(o) + 8);
                    tls.callbacks = U32(uint32_t(o) + 12);
                    tls.zero_fill = U32(uint32_t(o) + 16);
                    tls.characteristics = U32(uint32_t(o) + 20);
                }
            }
        }
        return true;
    }

    bool Parse(std::vector<uint8_t> data, std::string& error) {
        file = std::move(data);
        if (file.size() >= 0x100 && file[0] == 'M' && file[1] == 'Z') {
            return ParsePe(error);
        }
        if (file.size() < 0x180 || std::memcmp(file.data(), "XBEH", 4)) {
            error = "not an XBE or PE32";
            return false;
        }
        base = U32(0x104);
        header_size = U32(0x108);
        image_size = U32(0x10C);
        cert = U32(0x118);
        uint32_t nsec = U32(0x11C), sec_addr = U32(0x120);
        init_flags = U32(0x124);
        uint32_t ep = U32(0x128), kt = U32(0x158);
        tls_addr = U32(0x12C);
        stack_commit = U32(0x130);
        heap_reserve = U32(0x134);
        heap_commit = U32(0x138);
        auto inside = [&](uint32_t v) { return v >= base && v < base + image_size; };
        if (inside(ep ^ kRetailEntryKey) && inside(kt ^ kRetailThunkKey)) {
            entry = ep ^ kRetailEntryKey;
            kernel_thunk = kt ^ kRetailThunkKey;
        } else if (inside(ep ^ kDebugEntryKey) && inside(kt ^ kDebugThunkKey)) {
            entry = ep ^ kDebugEntryKey;
            kernel_thunk = kt ^ kDebugThunkKey;
            debug = true;
        } else {
            error = "entry point key not recognised";
            return false;
        }
        for (uint32_t i = 0; i < nsec; i++) {
            uint32_t o = sec_addr - base + i * 56;
            Section s;
            s.flags = U32(o);
            s.va = U32(o + 4);
            s.vsize = U32(o + 8);
            s.raw = U32(o + 12);
            s.rsize = U32(o + 16);
            uint32_t name = U32(o + 20);
            if (name - base < header_size)
                s.name = reinterpret_cast<const char*>(file.data() + (name - base));
            sections.push_back(s);
        }
        uint32_t nlib = U32(0x160), lib_addr = U32(0x164);
        for (uint32_t i = 0; i < nlib && lib_addr; i++) {
            uint32_t o = lib_addr - base + i * 16;
            Library l;
            char n[9] = {};
            std::memcpy(n, file.data() + o, 8);
            l.name = n;
            std::memcpy(&l.major, file.data() + o + 8, 8);  // major, minor, build and flags, four uint16 in order
            libraries.push_back(l);
        }
        if (cert - base + 12 <= file.size()) title_id = U32(cert - base + 8);  // certificate +8 is the title id
        if (tls_addr) {
            int64_t o = Offset(tls_addr);
            if (o >= 0) {
                tls.data_start = U32(uint32_t(o));
                tls.data_end = U32(uint32_t(o) + 4);
                tls.index_addr = U32(uint32_t(o) + 8);
                tls.callbacks = U32(uint32_t(o) + 12);
                tls.zero_fill = U32(uint32_t(o) + 16);
                tls.characteristics = U32(uint32_t(o) + 20);
            }
        }
        return true;
    }
};

}  // namespace xbe
