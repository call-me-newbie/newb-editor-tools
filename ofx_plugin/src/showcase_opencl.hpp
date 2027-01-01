#pragma once

#include "showcase_core.hpp"

namespace simple_showcase {

struct OpenCLBufferDesc {
    void* clMem = nullptr;
    int width = 0;
    int height = 0;
    int rowFloats = 0;
};

bool isOpenCLAvailable();

bool runOpenCLShowcase(
    void* clCmdQueue,
    const OpenCLBufferDesc& dst,
    const OpenCLBufferDesc& src,
    const ShowcaseParams& params
);

} // namespace simple_showcase
