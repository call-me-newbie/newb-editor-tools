#pragma once

#include "deflicker_core.hpp"

namespace hybrid_deflicker {

#ifdef __APPLE__

struct MetalBufferDesc {
    void* mtlBuffer = nullptr; // id<MTLBuffer>
    int width = 0;
    int height = 0;
    int rowFloats = 0;         // rowBytes / sizeof(float), typically width * 4
};

/**
 * Full Apple Metal GPU render path for DaVinci Resolve:
 *   1. GPU anti-aliased 4x4 downsamples source MTLBuffers into tiny 640x480 float luma buffers
 *   2. Runs cached Hybrid Fine + Half-Coarse DIS optical flow (plus fast chained flow composition in Heavy mode)
 *   3. Runs overshoot-free bicubic Catmull-Rom GPU warp + 3-frame/5-frame blend into dst
 *   4. Runs low-res separable illumination blur + detail-preserving sharpness restore in-place on dst
 */
bool runMetalDeflicker(
    void* metalCmdQueue,
    const MetalBufferDesc& dst,
    const MetalBufferDesc& curr,
    const MetalBufferDesc* prev1,
    const MetalBufferDesc* next1,
    const MetalBufferDesc* prev2,
    const MetalBufferDesc* next2,
    const DeflickerParams& params,
    DeflickerCache* cache
);

#endif // __APPLE__

} // namespace hybrid_deflicker
