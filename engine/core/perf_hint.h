#pragma once

#include <cstdint>

namespace br::perf {

// Register the calling thread (game thread / Vulkan render thread) with Android ADPF
// (APerformanceHintManager, Android 13+) so the SoC DVFS governor schedules big cores proactively.
void JoinThread();

// Report actual frame work duration (nanoseconds) and target FPS (30/60/90; 0 = 60 default).
void ReportFrame(int64_t work_ns, int target_fps);

}  // namespace br::perf
