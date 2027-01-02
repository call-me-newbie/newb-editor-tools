#pragma once

#include "cta_core.hpp"

namespace simple_cta {

struct MetalBufferDesc {
    void* mtlBuffer = nullptr;
    int width = 0;
    int height = 0;
    int rowFloats = 0;
};

bool runMetalCta(
    void* metalCommandQueue,
    const MetalBufferDesc& dst,
    const CtaParams& params,
    CtaCache* cache = nullptr
);

} // namespace simple_cta
