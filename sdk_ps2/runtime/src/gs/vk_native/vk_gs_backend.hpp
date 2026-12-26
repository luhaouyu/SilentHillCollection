#pragma once

// Reusable Native Vulkan 1.1 PS2 GS SDK — Drop-in ps2::gs::Backend Plugin ("vk_native")
// Zero PCSX2 code. Zero runtime glslang dependency. Optimized for Android Mali & Adreno TBDR GPUs.

#include "../backend.hpp"

namespace ps2::gs::vk_native {

// Returns the reusable Native Vulkan PS2 GS backend descriptor (name = "vk_native").
const Backend& backend();

// Explicitly registers the "vk_native" backend with ps2::gs::offer().
// Also invoked automatically on library load when linked.
void register_backend();

}  // namespace ps2::gs::vk_native
