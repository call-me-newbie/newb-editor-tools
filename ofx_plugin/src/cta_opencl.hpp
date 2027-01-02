#pragma once

#include "cta_core.hpp"

namespace simple_cta {

struct OpenCLBufferDesc {
    void* clMem = nullptr;
    int width = 0;
    int height = 0;
    int rowFloats = 0;
};

bool isOpenCLAvailable();

bool runOpenCLCta(
    void* clCommandQueue,
    const OpenCLBufferDesc& dst,
    const CtaParams& params,
    CtaCache* cache = nullptr
);

} // namespace simple_cta
