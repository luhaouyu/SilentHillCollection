#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace br::storage {

#ifdef SH_GAME_SH4
inline constexpr const char* kGameTitle    = "Silent Hill 4: The Room";
inline constexpr const char* kGameId       = "sh4";
inline constexpr const char* kExpectedSha1 = "b1de953b8a85c99a60442ab9c3e0a5e60c8823f9";
#elif defined(SH_GAME_SH3_PC)
inline constexpr const char* kGameTitle    = "Silent Hill 3";
inline constexpr const char* kGameId       = "sh3_pc";
inline constexpr const char* kExpectedSha1 = "aa2aca6dba19bf510c9c2e92eefdc15e98266581";
#else
inline constexpr const char* kGameTitle    = "Silent Hill 2: Restless Dreams";
inline constexpr const char* kGameId       = "sh2";
inline constexpr const char* kExpectedSha1 = "d17c832b5a2ea08ec98360e2e5e16e012793caa2";
#endif

struct ResolvedPaths {
    std::filesystem::path project_dir;     // e.g. /storage/emulated/0/SilentHillCollection/sh4 or /SilentHill2
    std::filesystem::path internal_dir;    // app files dir (fast native internal storage for caches)
    std::filesystem::path hdd_dir;         // <project_dir>/hdd
    std::filesystem::path config_dir;      // <project_dir>/config
    std::filesystem::path shader_cache;    // <internal_dir>/shader_cache_<game>
    std::string custom_iso_path;           // optional SAF /proc/self/fd/N or explicit ISO path
};

void Configure(const std::string& project_dir, const std::string& internal_dir, const std::string& custom_iso);
const ResolvedPaths& Paths();
void SetCustomIso(const std::string& custom_iso);

// Locates & mounts the active game's Original Xbox ISO (verified by default.xbe SHA-1) without copying.
bool MountAndLoadXbe(std::vector<uint8_t>& out_xbe, std::string& out_error);
std::string ActiveIsoPath();

}  // namespace br::storage
