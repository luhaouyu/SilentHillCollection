#include "core/storage.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>

#include "core/log.h"
#include "image_symbols.h"
#include "kernel/disc.h"

namespace fs = std::filesystem;

namespace br::storage {

namespace {
ResolvedPaths g_paths;
std::string g_active_iso;

std::string Sha1Hex(const uint8_t* data, size_t len) {
    uint32_t h0 = 0x67452301, h1 = 0xEFCDAB89, h2 = 0x98BADCFE, h3 = 0x10325476, h4 = 0xC3D2E1F0;
    auto rol = [](uint32_t v, int s) { return (v << s) | (v >> (32 - s)); };
    size_t padded = ((len + 9 + 63) / 64) * 64;
    std::vector<uint8_t> buf(padded, 0);
    std::memcpy(buf.data(), data, len);
    buf[len] = 0x80;
    uint64_t bits = uint64_t(len) * 8;
    for (int i = 0; i < 8; ++i) buf[padded - 1 - i] = uint8_t(bits >> (i * 8));

    for (size_t off = 0; off < padded; off += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = (uint32_t(buf[off + i * 4]) << 24) | (uint32_t(buf[off + i * 4 + 1]) << 16) |
                   (uint32_t(buf[off + i * 4 + 2]) << 8) | uint32_t(buf[off + i * 4 + 3]);
        }
        for (int i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h0, b = h1, c = h2, d = h3, e = h4;
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | ((~b) & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t tmp = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = tmp;
        }
        h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
    }
    char hex[41];
    std::snprintf(hex, sizeof(hex), "%08x%08x%08x%08x%08x", h0, h1, h2, h3, h4);
    return hex;
}

bool TryMountIso(const fs::path& iso_path, std::vector<uint8_t>& out_xbe, bool require_sha, std::string& err) {
    auto disc = std::make_unique<kernel::Disc>();
    if (!disc->Open(iso_path, err)) return false;
    std::vector<uint8_t> xbe;
    if (!disc->Load("default.xbe", xbe)) {
        err = "ISO does not contain default.xbe";
        return false;
    }
    std::string sha = Sha1Hex(xbe.data(), xbe.size());
    if (sha != kExpectedSha1) {
        if (require_sha) {
            err = "default.xbe SHA-1 mismatch (" + sha + ")";
            return false;
        }
        LOGW("storage: ISO %s has default.xbe SHA-1 %s (expected %s for %s)",
             iso_path.string().c_str(), sha.c_str(), kExpectedSha1, kGameTitle);
    } else {
        LOGI("storage: verified %s ISO: %s", kGameTitle, iso_path.string().c_str());
    }
    g_active_iso = iso_path.string();
    kernel::MountDisc(std::move(disc));
    out_xbe = std::move(xbe);
    return true;
}

bool HasIsoExtension(const fs::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return ext == ".iso" || ext == ".xiso";
}

int NameScore(const fs::path& p) {
    std::string n = p.filename().string();
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
#ifdef SH_GAME_SH4
    if (n.find("room") != std::string::npos || n.find("sh4") != std::string::npos ||
        n.find("hill 4") != std::string::npos || n.find("hill4") != std::string::npos) return 3;
    if (n.find("silent") != std::string::npos) return 1;
#else
    if (n.find("restless") != std::string::npos || n.find("sh2") != std::string::npos ||
        n.find("hill 2") != std::string::npos || n.find("hill2") != std::string::npos) return 3;
    if (n.find("silent") != std::string::npos) return 1;
#endif
    return 0;
}
}  // namespace

void Configure(const std::string& project_dir, const std::string& internal_dir, const std::string& custom_iso) {
#ifdef SH_GAME_SH4
    const char* default_dir = "/storage/emulated/0/SilentHillCollection/sh4";
#elif defined(SH_GAME_SH3_PC)
    const char* default_dir = "/storage/emulated/0/SilentHillCollection/sh3_pc";
#else
    const char* default_dir = "/storage/emulated/0/SilentHill2";
#endif
    g_paths.project_dir = project_dir.empty() ? fs::path(default_dir) : fs::path(project_dir);
    g_paths.internal_dir = internal_dir.empty() ? g_paths.project_dir : fs::path(internal_dir);
    g_paths.hdd_dir = g_paths.project_dir / "hdd";
    g_paths.config_dir = g_paths.project_dir / "config";
    g_paths.shader_cache = g_paths.internal_dir / (std::string("shader_cache_") + kGameId);
    g_paths.custom_iso_path = custom_iso;

    std::error_code ec;
    fs::create_directories(g_paths.project_dir, ec);
    fs::create_directories(g_paths.hdd_dir, ec);
    fs::create_directories(g_paths.config_dir, ec);
    fs::create_directories(g_paths.shader_cache, ec);
}

const ResolvedPaths& Paths() { return g_paths; }
std::string ActiveIsoPath() { return g_active_iso; }

void SetCustomIso(const std::string& custom_iso) { g_paths.custom_iso_path = custom_iso; }

bool MountAndLoadXbe(std::vector<uint8_t>& out_xbe, std::string& out_error) {
#ifdef SH_GAME_SH3_PC
    std::error_code ec;
    auto try_pe = [&](const fs::path& exe_path) -> bool {
        if (!fs::is_regular_file(exe_path, ec)) return false;
        std::ifstream f(exe_path, std::ios::binary);
        std::vector<uint8_t> buf((std::istreambuf_iterator<char>(f)), {});
        if (buf.size() < 0x1000 || buf[0] != 'M' || buf[1] != 'Z') return false;
        std::string sha = Sha1Hex(buf.data(), buf.size());
        if (sha != kExpectedSha1) {
            LOGW("storage: sh3.exe SHA-1 %s (expected %s) — booting anyway", sha.c_str(), kExpectedSha1);
        } else {
            LOGI("storage: verified Silent Hill 3 PC executable: %s", exe_path.string().c_str());
        }
        g_paths.project_dir = exe_path.parent_path();
        g_active_iso = exe_path.string();
        out_xbe = std::move(buf);
        return true;
    };

    if (!g_paths.custom_iso_path.empty()) {
        fs::path cp(g_paths.custom_iso_path);
        if (fs::is_directory(cp, ec)) {
            if (try_pe(cp / "sh3.exe") || try_pe(cp / "SH3.exe") || try_pe(cp / "Silent Hill 3" / "sh3.exe")) return true;
        } else if (try_pe(cp)) {
            return true;
        }
    }

    std::vector<fs::path> pc_dirs = {
        g_paths.project_dir,
        g_paths.project_dir / "Silent Hill 3",
        fs::path("/storage/emulated/0/SilentHillCollection/sh3_pc"),
        fs::path("/storage/emulated/0/SilentHillCollection/sh3_pc/Silent Hill 3"),
        fs::path("/storage/emulated/0/SilentHillCollection/Silent Hill 3"),
        fs::path("/storage/emulated/0/SilentHillCollection/sh3"),
        fs::path("/storage/emulated/0/SilentHillCollection"),
    };
    for (const auto& d : pc_dirs) {
        if (try_pe(d / "sh3.exe") || try_pe(d / "SH3.exe")) return true;
    }
    out_error = "Extract Silent Hill 3 PC (sh3.exe + data/) into /storage/emulated/0/SilentHillCollection/sh3_pc/";
    LOGE("storage: %s", out_error.c_str());
    return false;
#else
    std::string err;

    // 1. Explicit ISO path passed from Launcher or Android SAF
    if (!g_paths.custom_iso_path.empty()) {
        LOGI("storage: trying user-selected image %s", g_paths.custom_iso_path.c_str());
        if (TryMountIso(g_paths.custom_iso_path, out_xbe, false, err)) return true;
        LOGW("storage: custom ISO failed (%s), scanning collection directories", err.c_str());
    }

    // 2. Auto-scan project_dir + standard Collection / legacy folders so users don't have to move existing ISOs
    std::vector<fs::path> scan_dirs = {
        g_paths.project_dir,
        fs::path("/storage/emulated/0/SilentHillCollection"),
        fs::path("/storage/emulated/0/SilentHillCollection") / kGameId,
        fs::path("/storage/emulated/0/SilentHillCColletion"),
#ifndef SH_GAME_SH4
        fs::path("/storage/emulated/0/SilentHill2"),
#else
        fs::path("/storage/emulated/0/SilentHill4"),
#endif
    };

    std::error_code ec;
    std::vector<fs::path> candidates;
    for (const auto& dir : scan_dirs) {
        if (!fs::exists(dir, ec)) continue;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (entry.is_regular_file(ec) && HasIsoExtension(entry.path())) {
                candidates.push_back(entry.path());
            }
        }
    }
    std::sort(candidates.begin(), candidates.end(), [](const fs::path& a, const fs::path& b) {
        return NameScore(a) > NameScore(b);
    });

    // Pass A: exact SHA-1 match (guarantees we never accidentally boot SH2 ISO in SH4 engine or vice versa!)
    for (const auto& iso : candidates) {
        if (TryMountIso(iso, out_xbe, true, err)) return true;
    }
    // Pass B: fallback for region/patched ISO whose filename matches this game
    for (const auto& iso : candidates) {
        if (NameScore(iso) >= 3 && TryMountIso(iso, out_xbe, false, err)) return true;
    }

    // 3. Fallback: extracted default.xbe directly inside project_dir
    fs::path raw_xbe = g_paths.project_dir / "default.xbe";
    if (fs::exists(raw_xbe, ec)) {
        std::ifstream f(raw_xbe, std::ios::binary);
        out_xbe.assign((std::istreambuf_iterator<char>(f)), {});
        if (!out_xbe.empty()) {
            g_active_iso = raw_xbe.string();
            LOGI("storage: loaded extracted %s (%zu bytes)", raw_xbe.string().c_str(), out_xbe.size());
            return true;
        }
    }

    out_error = std::string("No valid ") + kGameTitle + " ISO found in /storage/emulated/0/SilentHillCollection/";
    LOGE("storage: %s", out_error.c_str());
    return false;
#endif
}

}  // namespace br::storage
