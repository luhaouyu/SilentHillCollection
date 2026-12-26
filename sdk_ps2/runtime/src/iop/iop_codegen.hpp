#pragma once

// Reusable MIPS R3000A (PS2 IOP) -> C++ AOT Block Cluster Code Generator
// Matches sdk_ps2/runtime/src/iop/cpu.cpp & iop_live.cpp NativeCtx ABI bit-for-bit.

#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace ps2::iop::codegen {

inline constexpr std::uint32_t kIopRamSize = 2u << 20;

struct AotBlockInput {
    std::uint32_t p = 0;
    std::uint64_t hash = 0;
    std::vector<std::uint32_t> words;
};

inline std::uint64_t block_hash(std::uint32_t p, const std::uint32_t *words, std::uint16_t n) {
    std::uint64_t h = 0xCBF29CE484222325ull;
    h = (h ^ p) * 0x100000001B3ull;
    h = (h ^ n) * 0x100000001B3ull;
    for (std::uint16_t i = 0; i < n; ++i) h = (h ^ words[i]) * 0x100000001B3ull;
    return h;
}

inline std::int32_t simm(std::uint32_t w) { return static_cast<std::int16_t>(w & 0xFFFFu); }

inline void emit_u32(std::string &out, std::uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%Xu", v);
    out += buf;
}

inline void emit_bail(std::string &out, std::uint32_t idx, std::uint32_t n) {
    char buf[192];
    if (idx + 1u == n) {
        std::snprintf(buf, sizeof buf,
                      "{ ctx->budget = budget + %uu; ctx->next = base + %uu; ctx->after = bnext; return 1; }",
                      n - idx, idx * 4u);
    } else {
        std::snprintf(buf, sizeof buf,
                      "{ ctx->budget = budget + %uu; ctx->next = base + %uu; ctx->after = base + %uu; return 1; }",
                      n - idx, idx * 4u, (idx + 1u) * 4u);
    }
    out += buf;
}

inline bool is_branch_or_jump(std::uint32_t w) {
    const std::uint32_t op = w >> 26;
    if (op == 0x00) {
        const std::uint32_t fn = w & 63u;
        return fn == 0x08 || fn == 0x09;
    }
    return op >= 0x01 && op <= 0x07;
}

inline void emit_insn(std::string &out, std::uint32_t w, std::uint32_t idx, std::uint32_t n, std::uint32_t bp) {
    const std::uint32_t op = w >> 26;
    const std::uint32_t rs = (w >> 21) & 31u;
    const std::uint32_t rt = (w >> 16) & 31u;
    const std::uint32_t rd = (w >> 11) & 31u;
    const std::uint32_t sa = (w >> 6) & 31u;
    const std::uint32_t imm = w & 0xFFFFu;
    const std::uint32_t simm_u = static_cast<std::uint32_t>(simm(w));
    const std::uint32_t bbytes = n * 4u;
    char buf[384];

    if (op == 0x00) {
        const std::uint32_t fn = w & 63u;
        switch (fn) {
        case 0x00:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] << %uu;\n", rd, rt, sa); out += buf; }
            return;
        case 0x02:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] >> %uu;\n", rd, rt, sa); out += buf; }
            return;
        case 0x03:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = static_cast<std::uint32_t>(static_cast<std::int32_t>(r[%u]) >> %uu);\n", rd, rt, sa); out += buf; }
            return;
        case 0x04:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] << (r[%u] & 31u);\n", rd, rt, rs); out += buf; }
            return;
        case 0x06:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] >> (r[%u] & 31u);\n", rd, rt, rs); out += buf; }
            return;
        case 0x07:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = static_cast<std::uint32_t>(static_cast<std::int32_t>(r[%u]) >> (r[%u] & 31u));\n", rd, rt, rs); out += buf; }
            return;
        case 0x08:
            std::snprintf(buf, sizeof buf, "  bnext = r[%u];\n", rs);
            out += buf;
            return;
        case 0x09:
            if (rd) {
                std::snprintf(buf, sizeof buf, "  { const std::uint32_t t_ = r[%u]; r[%u] = base + %uu; bnext = t_; }\n", rs, rd, idx * 4u + 8u);
            } else {
                std::snprintf(buf, sizeof buf, "  bnext = r[%u];\n", rs);
            }
            out += buf;
            return;
        case 0x0F: return;
        case 0x10:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = *hi;\n", rd); out += buf; }
            return;
        case 0x11:
            std::snprintf(buf, sizeof buf, "  *hi = r[%u];\n", rs);
            out += buf;
            return;
        case 0x12:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = *lo;\n", rd); out += buf; }
            return;
        case 0x13:
            std::snprintf(buf, sizeof buf, "  *lo = r[%u];\n", rs);
            out += buf;
            return;
        case 0x18:
            std::snprintf(buf, sizeof buf,
                          "  { const std::int64_t m_ = static_cast<std::int64_t>(static_cast<std::int32_t>(r[%u])) * static_cast<std::int32_t>(r[%u]);"
                          " *lo = static_cast<std::uint32_t>(m_); *hi = static_cast<std::uint32_t>(static_cast<std::uint64_t>(m_) >> 32); }\n",
                          rs, rt);
            out += buf;
            return;
        case 0x19:
            std::snprintf(buf, sizeof buf,
                          "  { const std::uint64_t m_ = static_cast<std::uint64_t>(r[%u]) * r[%u];"
                          " *lo = static_cast<std::uint32_t>(m_); *hi = static_cast<std::uint32_t>(m_ >> 32); }\n",
                          rs, rt);
            out += buf;
            return;
        case 0x1A:
            std::snprintf(buf, sizeof buf,
                          "  { const auto n_ = static_cast<std::int32_t>(r[%u]), q_ = static_cast<std::int32_t>(r[%u]);"
                          " if (q_ == 0) { *lo = n_ < 0 ? 1u : 0xFFFFFFFFu; *hi = static_cast<std::uint32_t>(n_); }"
                          " else if (n_ == INT32_MIN && q_ == -1) { *lo = static_cast<std::uint32_t>(INT32_MIN); *hi = 0; }"
                          " else { *lo = static_cast<std::uint32_t>(n_ / q_); *hi = static_cast<std::uint32_t>(n_ %% q_); } }\n",
                          rs, rt);
            out += buf;
            return;
        case 0x1B:
            std::snprintf(buf, sizeof buf,
                          "  { const std::uint32_t n_ = r[%u], q_ = r[%u];"
                          " if (q_ == 0) { *lo = 0xFFFFFFFFu; *hi = n_; }"
                          " else { *lo = n_ / q_; *hi = n_ %% q_; } }\n",
                          rs, rt);
            out += buf;
            return;
        case 0x20: case 0x21:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] + r[%u];\n", rd, rs, rt); out += buf; }
            return;
        case 0x22: case 0x23:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] - r[%u];\n", rd, rs, rt); out += buf; }
            return;
        case 0x24:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] & r[%u];\n", rd, rs, rt); out += buf; }
            return;
        case 0x25:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] | r[%u];\n", rd, rs, rt); out += buf; }
            return;
        case 0x26:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] ^ r[%u];\n", rd, rs, rt); out += buf; }
            return;
        case 0x27:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = ~(r[%u] | r[%u]);\n", rd, rs, rt); out += buf; }
            return;
        case 0x2A:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = static_cast<std::int32_t>(r[%u]) < static_cast<std::int32_t>(r[%u]);\n", rd, rs, rt); out += buf; }
            return;
        case 0x2B:
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] < r[%u];\n", rd, rs, rt); out += buf; }
            return;
        default: return;
        }
    }

    switch (op) {
    case 0x01: {
        const std::uint32_t off = idx * 4u + 4u + (simm_u << 2);
        std::snprintf(buf, sizeof buf, "  { const bool t_ = static_cast<std::int32_t>(r[%u]) %s 0;", rs, (rt & 1u) ? ">=" : "<");
        out += buf;
        if ((rt & 0x1Eu) == 0x10u) {
            std::snprintf(buf, sizeof buf, " r[31] = base + %uu;", idx * 4u + 8u);
            out += buf;
        }
        std::snprintf(buf, sizeof buf, " if (t_) bnext = base + 0x%Xu; }\n", off);
        out += buf;
        return;
    }
    case 0x02:
        std::snprintf(buf, sizeof buf, "  bnext = (base & 0xF0000000u) | 0x%Xu;\n", (w & 0x03FFFFFFu) << 2);
        out += buf;
        return;
    case 0x03:
        std::snprintf(buf, sizeof buf, "  r[31] = base + %uu; bnext = (base & 0xF0000000u) | 0x%Xu;\n", idx * 4u + 8u, (w & 0x03FFFFFFu) << 2);
        out += buf;
        return;
    case 0x04:
        std::snprintf(buf, sizeof buf, "  if (r[%u] == r[%u]) bnext = base + 0x%Xu;\n", rs, rt, idx * 4u + 4u + (simm_u << 2));
        out += buf;
        return;
    case 0x05:
        std::snprintf(buf, sizeof buf, "  if (r[%u] != r[%u]) bnext = base + 0x%Xu;\n", rs, rt, idx * 4u + 4u + (simm_u << 2));
        out += buf;
        return;
    case 0x06:
        std::snprintf(buf, sizeof buf, "  if (static_cast<std::int32_t>(r[%u]) <= 0) bnext = base + 0x%Xu;\n", rs, idx * 4u + 4u + (simm_u << 2));
        out += buf;
        return;
    case 0x07:
        std::snprintf(buf, sizeof buf, "  if (static_cast<std::int32_t>(r[%u]) > 0) bnext = base + 0x%Xu;\n", rs, idx * 4u + 4u + (simm_u << 2));
        out += buf;
        return;
    case 0x08: case 0x09:
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] + 0x%Xu;\n", rt, rs, simm_u); out += buf; }
        return;
    case 0x0A:
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = static_cast<std::int32_t>(r[%u]) < static_cast<std::int32_t>(0x%Xu);\n", rt, rs, simm_u); out += buf; }
        return;
    case 0x0B:
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] < 0x%Xu;\n", rt, rs, simm_u); out += buf; }
        return;
    case 0x0C:
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] & 0x%Xu;\n", rt, rs, imm); out += buf; }
        return;
    case 0x0D:
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] | 0x%Xu;\n", rt, rs, imm); out += buf; }
        return;
    case 0x0E:
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] ^ 0x%Xu;\n", rt, rs, imm); out += buf; }
        return;
    case 0x0F:
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = 0x%Xu;\n", rt, w << 16); out += buf; }
        return;
    case 0x20: case 0x21: case 0x23: case 0x24: case 0x25: {
        const char *ty = (op == 0x20 || op == 0x24) ? "std::uint8_t" : (op == 0x21 || op == 0x25) ? "std::uint16_t" : "std::uint32_t";
        std::snprintf(buf, sizeof buf, "  { const std::uint32_t p_ = (r[%u] + 0x%Xu) & 0x1FFFFFFFu; if (p_ >= 0x00800000u) [[unlikely]] ", rs, simm_u);
        out += buf;
        emit_bail(out, idx, n);
        if (rt) {
            std::snprintf(buf, sizeof buf, " %s v_; std::memcpy(&v_, ram + (p_ & 0x1FFFFFu), sizeof(%s)); ", ty, ty);
            out += buf;
            if (op == 0x20) std::snprintf(buf, sizeof buf, "r[%u] = static_cast<std::uint32_t>(static_cast<std::int8_t>(v_)); }\n", rt);
            else if (op == 0x21) std::snprintf(buf, sizeof buf, "r[%u] = static_cast<std::uint32_t>(static_cast<std::int16_t>(v_)); }\n", rt);
            else std::snprintf(buf, sizeof buf, "r[%u] = v_; }\n", rt);
            out += buf;
        } else {
            out += " }\n";
        }
        return;
    }
    case 0x22:
        std::snprintf(buf, sizeof buf,
                      "  { const std::uint32_t a_ = r[%u] + 0x%Xu, sh_ = (3u - (a_ & 3u)) * 8u, p_ = (a_ & ~3u) & 0x1FFFFFFFu;"
                      " if (p_ >= 0x00800000u) [[unlikely]] ",
                      rs, simm_u);
        out += buf;
        emit_bail(out, idx, n);
        if (rt) {
            std::snprintf(buf, sizeof buf,
                          " std::uint32_t m_; std::memcpy(&m_, ram + (p_ & 0x1FFFFFu), 4);"
                          " r[%u] = (m_ << sh_) | (sh_ ? (r[%u] & ((1u << sh_) - 1u)) : 0u); }\n",
                          rt, rt);
            out += buf;
        } else {
            out += " }\n";
        }
        return;
    case 0x26:
        std::snprintf(buf, sizeof buf,
                      "  { const std::uint32_t a_ = r[%u] + 0x%Xu, sh_ = (a_ & 3u) * 8u, p_ = (a_ & ~3u) & 0x1FFFFFFFu;"
                      " if (p_ >= 0x00800000u) [[unlikely]] ",
                      rs, simm_u);
        out += buf;
        emit_bail(out, idx, n);
        if (rt) {
            std::snprintf(buf, sizeof buf,
                          " std::uint32_t m_; std::memcpy(&m_, ram + (p_ & 0x1FFFFFu), 4);"
                          " r[%u] = (m_ >> sh_) | (sh_ ? (r[%u] & ~(0xFFFFFFFFu >> sh_)) : 0u); }\n",
                          rt, rt);
            out += buf;
        } else {
            out += " }\n";
        }
        return;
    case 0x28: case 0x29: case 0x2B: {
        const unsigned sz = op == 0x28 ? 1u : op == 0x29 ? 2u : 4u;
        const char *ty = op == 0x28 ? "std::uint8_t" : op == 0x29 ? "std::uint16_t" : "std::uint32_t";
        std::snprintf(buf, sizeof buf,
                      "  { const std::uint32_t p_ = (r[%u] + 0x%Xu) & 0x1FFFFFFFu;"
                      " if (p_ >= 0x00800000u || watching || ((p_ & 0x1FFFFFu) - 0x%Xu + %uu) < %uu) [[unlikely]] ",
                      rs, simm_u, bp, sz - 1u, bbytes + sz - 1u);
        out += buf;
        emit_bail(out, idx, n);
        std::snprintf(buf, sizeof buf,
                      " const %s v_ = static_cast<%s>(r[%u]); std::memcpy(ram + (p_ & 0x1FFFFFu), &v_, %uu);"
                      " if (code_line_hit(code_lines, p_ & 0x1FFFFFu)%s) [[unlikely]] cur_epoch = ++(*epoch); }\n",
                      ty, ty, rt, sz,
                      sz > 1 ? (sz == 2 ? " || code_line_hit(code_lines, (p_ + 1u) & 0x1FFFFFu)" : " || code_line_hit(code_lines, (p_ + 3u) & 0x1FFFFFu)") : "");
        out += buf;
        return;
    }
    case 0x2A:
        std::snprintf(buf, sizeof buf,
                      "  { const std::uint32_t a_ = r[%u] + 0x%Xu, sh_ = (3u - (a_ & 3u)) * 8u, p_ = (a_ & ~3u) & 0x1FFFFFFFu;"
                      " if (p_ >= 0x00800000u || watching || ((p_ & 0x1FFFFFu) - 0x%Xu + 3u) < %uu) [[unlikely]] ",
                      rs, simm_u, bp, bbytes + 3u);
        out += buf;
        emit_bail(out, idx, n);
        std::snprintf(buf, sizeof buf,
                      " std::uint32_t m_; std::memcpy(&m_, ram + (p_ & 0x1FFFFFu), 4);"
                      " m_ = (r[%u] >> sh_) | (sh_ ? (m_ & ~(0xFFFFFFFFu >> sh_)) : 0u);"
                      " std::memcpy(ram + (p_ & 0x1FFFFFu), &m_, 4);"
                      " if (code_line_hit(code_lines, p_ & 0x1FFFFFu)) [[unlikely]] cur_epoch = ++(*epoch); }\n",
                      rt);
        out += buf;
        return;
    case 0x2E:
        std::snprintf(buf, sizeof buf,
                      "  { const std::uint32_t a_ = r[%u] + 0x%Xu, sh_ = (a_ & 3u) * 8u, p_ = (a_ & ~3u) & 0x1FFFFFFFu;"
                      " if (p_ >= 0x00800000u || watching || ((p_ & 0x1FFFFFu) - 0x%Xu + 3u) < %uu) [[unlikely]] ",
                      rs, simm_u, bp, bbytes + 3u);
        out += buf;
        emit_bail(out, idx, n);
        std::snprintf(buf, sizeof buf,
                      " std::uint32_t m_; std::memcpy(&m_, ram + (p_ & 0x1FFFFFu), 4);"
                      " m_ = (r[%u] << sh_) | (sh_ ? (m_ & ((1u << sh_) - 1u)) : 0u);"
                      " std::memcpy(ram + (p_ & 0x1FFFFFu), &m_, 4);"
                      " if (code_line_hit(code_lines, p_ & 0x1FFFFFu)) [[unlikely]] cur_epoch = ++(*epoch); }\n",
                      rt);
        out += buf;
        return;
    case 0x2F: return;
    default: return;
    }
}

inline std::string generate_aot_cluster_cpp(const std::vector<AotBlockInput> &batch, const std::string &reg_fn_name) {
    std::unordered_map<std::uint32_t, int> p_to_idx;
    p_to_idx.reserve(batch.size() * 2);
    for (std::size_t i = 0; i < batch.size(); ++i) {
        auto [it, inserted] = p_to_idx.emplace(batch[i].p, static_cast<int>(i));
        if (!inserted) it->second = -1;
    }

    std::string out;
    out.reserve(batch.size() * 1024 + 4096);
    out += "#include \"ps2/iop_live.hpp\"\n#include <climits>\n#include <cstdint>\n#include <cstring>\n\n";
    out += "namespace ps2::iop { void register_aot_blocks(const live::CompiledBlock *table, std::uint32_t count); }\n\n";
    out += "namespace {\nusing ps2::iop::live::NativeCtx;\nusing ps2::iop::live::CompiledBlock;\n\n";
    out += "static inline bool code_line_hit(const std::uint64_t *lines, std::uint32_t q) {\n"
           "    return ((lines[q >> 12] >> ((q >> 6) & 63u)) & 1u) != 0;\n"
           "}\n"
           "static inline void mark_code_lines(std::uint64_t *lines, std::uint32_t bp, std::uint32_t n) {\n"
           "    const std::uint32_t end = bp + n * 4u;\n"
           "    for (std::uint32_t q = bp; q < end; q += 4u)\n"
           "        lines[q >> 12] |= std::uint64_t{1} << ((q >> 6) & 63u);\n"
           "}\n"
           "static inline bool check_words(const std::uint8_t *have, const std::uint32_t *want, std::uint32_t n) {\n"
           "    std::uint32_t diff = 0;\n"
           "    for (std::uint32_t i = 0; i < n; ++i) {\n"
           "        std::uint32_t x;\n"
           "        std::memcpy(&x, have + i * 4u, 4);\n"
           "        diff |= x ^ want[i];\n"
           "    }\n"
           "    return diff == 0;\n"
           "}\n\n";

    char buf[1024];
    for (std::size_t i = 0; i < batch.size(); ++i) {
        std::snprintf(buf, sizeof buf, "static const std::uint32_t kWords_%zu[%zu] = {", i, batch[i].words.size());
        out += buf;
        for (std::size_t j = 0; j < batch[i].words.size(); ++j) {
            if (j) out += ',';
            emit_u32(out, batch[i].words[j]);
        }
        out += "};\n";
    }
    std::snprintf(buf, sizeof buf, "static std::uint64_t g_valid_epoch[%zu] = {};\n\n", batch.size());
    out += buf;

    out += "static int run_cluster(NativeCtx *__restrict ctx, std::uint32_t start_id) {\n"
           "    std::uint32_t *__restrict r = ctx->r;\n"
           "    std::uint32_t *__restrict hi = ctx->hi;\n"
           "    std::uint32_t *__restrict lo = ctx->lo;\n"
           "    std::uint8_t *__restrict ram = ctx->ram;\n"
           "    std::uint64_t *__restrict code_lines = ctx->code_lines;\n"
           "    std::uint64_t *__restrict epoch = ctx->epoch;\n"
           "    const bool watching = (*ctx->watch_hi != 0);\n"
           "    std::int64_t budget = ctx->budget;\n"
           "    std::uint32_t base = ctx->next;\n"
           "    std::uint64_t cur_epoch = *epoch;\n"
           "    std::uint32_t bnext = 0;\n"
           "    switch (start_id) {\n";
    for (std::size_t i = 0; i < batch.size(); ++i) {
        std::snprintf(buf, sizeof buf, "    case %zuu: goto E_%zu;\n", i, i);
        out += buf;
    }
    out += "    default: return 0;\n    }\n";

    for (std::size_t i = 0; i < batch.size(); ++i) {
        const auto &b = batch[i];
        const auto n = static_cast<std::uint32_t>(b.words.size());
        std::snprintf(buf, sizeof buf,
                      "V_%zu:\n"
                      "  if (budget < %u) { ctx->budget = budget; ctx->next = base; ctx->after = base + 4u; return 0; }\n"
                      "  if (g_valid_epoch[%zu] != cur_epoch) [[unlikely]] {\n"
                      "    if (!check_words(ram + 0x%Xu, kWords_%zu, %uu)) { ctx->budget = budget; ctx->next = base; ctx->after = base + 4u; return 0; }\n"
                      "    mark_code_lines(code_lines, 0x%Xu, %uu);\n"
                      "    g_valid_epoch[%zu] = cur_epoch;\n"
                      "  }\n"
                      "  goto L_%zu;\n"
                      "E_%zu:\n"
                      "  g_valid_epoch[%zu] = cur_epoch;\n"
                      "L_%zu:\n"
                      "  budget -= %u;\n"
                      "  bnext = base + %uu;\n",
                      i, n, i, b.p, i, n, b.p, n, i, i, i, i, i, n, n * 4u);
        out += buf;

        for (std::uint32_t idx = 0; idx < n; ++idx) emit_insn(out, b.words[idx], idx, n, b.p);

        const auto lookup_target = [&](std::uint32_t tp) -> int {
            const auto it = p_to_idx.find(tp);
            return it == p_to_idx.end() ? -1 : it->second;
        };

        if (n >= 2 && is_branch_or_jump(b.words[n - 2])) {
            const std::uint32_t bw = b.words[n - 2];
            const std::uint32_t bop = bw >> 26;
            if (bop == 0x02 || bop == 0x03) {
                const std::uint32_t tp = ((bw & 0x03FFFFFFu) << 2) & (kIopRamSize - 1u);
                const int jt = lookup_target(tp);
                if (jt >= 0) {
                    std::snprintf(buf, sizeof buf, "  if ((bnext & 0x1FFFFFFFu) < 0x00800000u) [[likely]] { base = bnext; goto V_%d; }\n", jt);
                    out += buf;
                }
            } else if (bop == 0x01 || (bop >= 0x04 && bop <= 0x07)) {
                const std::uint32_t taken_off = (n - 2u) * 4u + 4u + (static_cast<std::uint32_t>(simm(bw)) << 2);
                const std::uint32_t tp = (b.p + taken_off) & (kIopRamSize - 1u);
                const std::uint32_t fp = (b.p + n * 4u) & (kIopRamSize - 1u);
                const int jt = lookup_target(tp);
                const int jf = lookup_target(fp);
                if (jt >= 0) {
                    std::snprintf(buf, sizeof buf,
                                  "  if (bnext == base + 0x%Xu && (bnext & 0x1FFFFFFFu) < 0x00800000u) { base = bnext; goto V_%d; }\n",
                                  taken_off, jt);
                    out += buf;
                }
                if (jf >= 0 && (jt < 0 || fp != tp)) {
                    std::snprintf(buf, sizeof buf,
                                  "  if (bnext == base + %uu && (bnext & 0x1FFFFFFFu) < 0x00800000u) { base = bnext; goto V_%d; }\n",
                                  n * 4u, jf);
                    out += buf;
                }
            }
        } else {
            const std::uint32_t fp = (b.p + n * 4u) & (kIopRamSize - 1u);
            const int jf = lookup_target(fp);
            if (jf >= 0) {
                std::snprintf(buf, sizeof buf, "  if ((bnext & 0x1FFFFFFFu) < 0x00800000u) [[likely]] { base = bnext; goto V_%d; }\n", jf);
                out += buf;
            }
        }
        out += "  ctx->budget = budget; ctx->next = bnext; ctx->after = bnext + 4u; return 0;\n";
    }
    out += "}\n\n";

    for (std::size_t i = 0; i < batch.size(); ++i) {
        std::snprintf(buf, sizeof buf, "static int fn_%zu(NativeCtx *ctx) { return run_cluster(ctx, %zuu); }\n", i, i);
        out += buf;
    }
    out += "\nstatic const CompiledBlock kTable[] = {\n";
    for (std::size_t i = 0; i < batch.size(); ++i) {
        std::snprintf(buf, sizeof buf, "    {0x%Xu, 0x%llXull, &fn_%zu},\n",
                      batch[i].p, static_cast<unsigned long long>(batch[i].hash), i);
        out += buf;
    }
    out += "};\n}  // namespace\n\n";
    std::snprintf(buf, sizeof buf, "void %s() { ps2::iop::register_aot_blocks(kTable, %zuu); }\n",
                  reg_fn_name.c_str(), batch.size());
    out += buf;
    return out;
}

}  // namespace ps2::iop::codegen
