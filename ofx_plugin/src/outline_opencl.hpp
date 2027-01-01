#pragma once

#include "outline_core.hpp"

namespace simple_outline {

struct OpenCLBufferDesc {
    void* clMem = nullptr; // cl_mem passed via kOfxImagePropData when OpenCL is enabled
    int width = 0;
    int height = 0;
    int rowFloats = 0;     // rowBytes / sizeof(float), typically width * 4
};

// Returns true if the OS OpenCL runtime (OpenCL.dll / libOpenCL.so.1) can be loaded dynamically.
bool isOpenCLAvailable();

// Cross-platform OpenCL GPU render path for Windows & Linux DaVinci Resolve
// (works on NVIDIA, AMD, and Intel GPUs with zero compile-time OpenCL SDK dependency).
bool runOpenCLOutlineAndFill(
    void* clCmdQueue,
    const OpenCLBufferDesc& dst,
    const OpenCLBufferDesc& src,
    const OutlineParams& params,
    OutlineCache* cache
);

} // namespace simple_outline
