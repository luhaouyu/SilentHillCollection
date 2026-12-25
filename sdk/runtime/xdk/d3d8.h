#pragma once
#include <mutex>

#include "gpu/state.h"

namespace d3d {

gpu::State& State();
std::recursive_mutex& Lock();
void PresentOverlay(uint32_t surf_hdr, uint32_t src_rect, uint32_t dst_rect);
uint32_t GetBackBufferSurface(int32_t index);
uint32_t SwapFrame(uint32_t flags);
uint32_t ScratchPushBuffer();
void DrawIndexedUp(uint32_t prim, uint32_t index_count, const uint16_t* indices, const void* vertices, uint32_t stride);

}  // namespace d3d
