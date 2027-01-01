#pragma once

#include "outline_core.hpp"

namespace simple_outline {

struct MetalBufferDesc {
    void* mtlBuffer = nullptr; // id<MTLBuffer>
    int width = 0;
    int height = 0;
    int rowFloats = 0;         // rowBytes / sizeof(float)
};

// Zero-stall Apple Metal GPU execution for DaVinci Resolve macOS
bool runMetalOutlineAndFill(
    void* mtlCommandQueue,
    const MetalBufferDesc& dst,
    const MetalBufferDesc& src,
    const OutlineParams& params,
    OutlineCache* cache
);

} // namespace simple_outline
