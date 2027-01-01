#pragma once

#include "showcase_core.hpp"

namespace simple_showcase {

struct MetalBufferDesc {
    void* mtlBuffer = nullptr;
    int width = 0;
    int height = 0;
    int rowFloats = 0;
};

// Pure-GPU Apple Metal render path (zero CPU readbacks, 100% real-time even at 4K/8K).
bool runMetalShowcase(
    void* mtlCommandQueue,
    const MetalBufferDesc& dst,
    const MetalBufferDesc& src,
    const ShowcaseParams& params
);

} // namespace simple_showcase
