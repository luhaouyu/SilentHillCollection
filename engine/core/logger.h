#pragma once
#include <cstdint>
#include <filesystem>
#include <string>

namespace br::logger {

// Initializes advanced dual-sink logging in the internal SilentHill2 folder alongside the ISO:
//   <project_dir>/silenthill2.log          (always latest run, live-flushed)
//   <project_dir>/logs/silenthill2_NNN.log (rotated run archives)
//   <project_dir>/logs/crash_latest.log    (async-signal-safe native crash report)
void Initialize(const std::filesystem::path& project_dir);
void InstallCrashHandlers();
void SetVerbose(bool enabled);
bool IsVerbose();

// Lock-free breadcrumbs captured in native crash & freeze dumps
void SetStage(const char* stage);
void SetForeground(bool foreground);
void NotePresent(uint32_t presents);

std::string ActiveLogPath();
std::string CrashLogPath();
std::string FreezeLogPath();
std::string ReadTail(int max_lines);
std::string ReadFilteredTail(int max_lines, const std::string& filter);
std::string ExportDiagnosticSnapshot();
void ClearLogs();

}  // namespace br::logger
