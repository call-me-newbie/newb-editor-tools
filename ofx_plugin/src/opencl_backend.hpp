#pragma once

#include "deflicker_core.hpp"

namespace hybrid_deflicker {

struct OpenCLBufferDesc {
    void* clMem = nullptr;  // cl_mem (passed via kOfxImagePropData when OpenCL is enabled)
    int width = 0;
    int height = 0;
    int rowFloats = 0;      // rowBytes / sizeof(float), typically width * 4
};

/**
 * Returns true if the OS OpenCL runtime (OpenCL.dll / libOpenCL.so.1) is available
 * at runtime. Safe to call on machines without any OpenCL driver installed.
 */
bool isOpenCLAvailable();

/**
 * Cross-platform OpenCL GPU render path for Windows & Linux DaVinci Resolve
 * (works on NVIDIA, AMD, and Intel GPUs with zero link-time SDK dependency):
 *   1. GPU anti-aliased 4x4 downsamples source cl_mem buffers into tiny 640x480 float luma buffers
 *   2. Runs cached Hybrid Fine + Half-Coarse DIS optical flow (+ fast flow composition in Heavy mode)
 *   3. Runs overshoot-free bicubic Catmull-Rom GPU warp + 3-frame/5-frame blend into dst cl_mem
 *   4. Runs low-res separable illumination blur + detail-preserving sharpness restore in-place on dst
 */
bool runOpenCLDeflicker(
    void* clCmdQueue,
    const OpenCLBufferDesc& dst,
    const OpenCLBufferDesc& curr,
    const OpenCLBufferDesc* prev1,
    const OpenCLBufferDesc* next1,
    const OpenCLBufferDesc* prev2,
    const OpenCLBufferDesc* next2,
    const DeflickerParams& params,
    DeflickerCache* cache
);

} // namespace hybrid_deflicker
