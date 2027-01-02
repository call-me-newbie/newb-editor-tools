#import "outline_metal.hpp"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

namespace simple_outline {

namespace {

static const char* kOutlineMetalShaderSrc = R"(
#include <metal_stdlib>
using namespace metal;

struct HashUniforms {
    int width;
    int height;
    int rowFloats;
    int stepX;
    int stepY;
    int gridW;
    int gridH;
};

// 1) Ultra-fast 32x32 frame sampler on GPU (top-down row order matching CPU hashFrameRGBA32F)
kernel void SampleHashKernel(
    const device float* src      [[buffer(0)]],
    device uint* outSamples      [[buffer(1)]],
    constant HashUniforms& u     [[buffer(2)]],
    uint2 gid                    [[thread_position_in_grid]])
{
    if ((int)gid.x >= u.gridW || (int)gid.y >= u.gridH) return;
    int ty = (int)gid.y * u.stepY;
    int tx = (int)gid.x * u.stepX;
    if (tx >= u.width || ty >= u.height) {
        outSamples[gid.y * u.gridW + gid.x] = 0u;
        return;
    }
    // Flip Y to match top-down CPU coordinate system (OpenFX y=0 is bottom)
    int fy = u.height - 1 - ty;
    int idx = fy * u.rowFloats + tx * 4;
    uint r = (uint)(clamp(src[idx + 0], 0.0f, 1.0f) * 255.0f);
    uint g = (uint)(clamp(src[idx + 1], 0.0f, 1.0f) * 255.0f);
    uint b = (uint)(clamp(src[idx + 2], 0.0f, 1.0f) * 255.0f);
    uint a = (uint)(clamp(src[idx + 3], 0.0f, 1.0f) * 255.0f);
    outSamples[gid.y * u.gridW + gid.x] = (r) | (g << 8) | (b << 16) | (a << 24);
}

struct CompositeUniforms {
    int width;
    int height;
    int dstRowFloats;
    int roiX;
    int roiY;
    int roiW;
    int roiH;
    int numGroups;
    int hasStrokes;
    int hasShadow;
    float globalFill; // >= 0 when AllTogether/finished fast path, else -1
};

// 2) Zero-stall GPU composite directly into DaVinci Resolve's Metal output buffer!
kernel void CompositeOutlineKernel(
    device float* dst                 [[buffer(0)]],
    const device uchar4* fgRgba8      [[buffer(1)]],
    const device short* groupMap      [[buffer(2)]],
    const device uchar4* strokeRgba8  [[buffer(3)]],
    const device float* groupFill     [[buffer(4)]],
    constant CompositeUniforms& u     [[buffer(5)]],
    const device uchar* shadowU8      [[buffer(6)]],
    uint2 gid                         [[thread_position_in_grid]])
{
    int x = (int)gid.x;
    int y = (int)gid.y;
    if (x >= u.width || y >= u.height) return;

    // OpenFX Metal buffer y=0 is bottom; our ROI is top-down
    int ty = u.height - 1 - y;
    int dstIdx = y * u.dstRowFloats + x * 4;

    if (x < u.roiX || x >= u.roiX + u.roiW || ty < u.roiY || ty >= u.roiY + u.roiH) {
        dst[dstIdx + 0] = 0.0f;
        dst[dstIdx + 1] = 0.0f;
        dst[dstIdx + 2] = 0.0f;
        dst[dstIdx + 3] = 0.0f;
        return;
    }

    int rx = x - u.roiX;
    int ry = ty - u.roiY;
    int rIdx = ry * u.roiW + rx;

    uchar4 fg = fgRgba8[rIdx];
    float fa = (float)fg.w * (1.0f / 255.0f);
    float fillFactor = 0.0f;
    if (u.globalFill >= 0.0f) {
        fillFactor = u.globalFill;
    } else {
        int g = (int)groupMap[rIdx];
        if (g >= 0 && g < u.numGroups) {
            fillFactor = groupFill[g];
        }
    }

    float effA = fa * fillFactor;
    float shA = (u.hasShadow != 0) ? ((float)shadowU8[rIdx] * (1.0f / 255.0f)) : 0.0f;
    float fr = ((float)fg.x * (1.0f / 255.0f)) * effA;
    float fg_c = ((float)fg.y * (1.0f / 255.0f)) * effA;
    float fb = ((float)fg.z * (1.0f / 255.0f)) * effA;
    float baseA = clamp(effA + shA * (1.0f - effA), 0.0f, 1.0f);

    if (u.hasStrokes != 0) {
        uchar4 st = strokeRgba8[rIdx];
        if (st.w > 0) {
            float sr = (float)st.x * (1.0f / 255.0f);
            float sg = (float)st.y * (1.0f / 255.0f);
            float sb = (float)st.z * (1.0f / 255.0f);
            float sa = (float)st.w * (1.0f / 255.0f);
            float invSa = 1.0f - sa;
            dst[dstIdx + 0] = sr + fr * invSa;
            dst[dstIdx + 1] = sg + fg_c * invSa;
            dst[dstIdx + 2] = sb + fb * invSa;
            dst[dstIdx + 3] = clamp(sa + baseA * invSa, 0.0f, 1.0f);
            return;
        }
    }

    dst[dstIdx + 0] = fr;
    dst[dstIdx + 1] = fg_c;
    dst[dstIdx + 2] = fb;
    dst[dstIdx + 3] = baseA;
}

kernel void ClearOutputKernel(
    device float* dst [[buffer(0)]],
    constant int4& info [[buffer(1)]], // x=width, y=height, z=rowFloats
    uint2 gid [[thread_position_in_grid]])
{
    if ((int)gid.x >= info.x || (int)gid.y >= info.y) return;
    int idx = (int)gid.y * info.z + (int)gid.x * 4;
    dst[idx + 0] = 0.0f;
    dst[idx + 1] = 0.0f;
    dst[idx + 2] = 0.0f;
    dst[idx + 3] = 0.0f;
}
)";

struct HashUniforms {
    int width;
    int height;
    int rowFloats;
    int stepX;
    int stepY;
    int gridW;
    int gridH;
};

struct CompositeUniforms {
    int width;
    int height;
    int dstRowFloats;
    int roiX;
    int roiY;
    int roiW;
    int roiH;
    int numGroups;
    int hasStrokes;
    int hasShadow;
    float globalFill;
};

struct MetalState {
    std::mutex mutex;
    id<MTLDevice> device = nil;
    id<MTLComputePipelineState> hashPSO = nil;
    id<MTLComputePipelineState> compositePSO = nil;
    id<MTLComputePipelineState> clearPSO = nil;

    // Reusable shared buffers for zero-copy Apple Silicon GPU/CPU data transfer
    id<MTLBuffer> hashBuf = nil;
    size_t hashBufCap = 0;

    id<MTLBuffer> readbackBuf = nil;
    size_t readbackCap = 0;

    // Cached ROI GPU buffers matching cachedHash + cachedRemoveBg
    uint64_t cachedHash = 0;
    int cachedW = 0;
    int cachedH = 0;
    RemoveBgMode cachedRemoveBg = RemoveBgMode::Off;
    id<MTLBuffer> fgRgba8Buf = nil;
    id<MTLBuffer> groupMapBuf = nil;

    id<MTLBuffer> strokeRgba8Buf = nil;
    size_t strokeCap = 0;

    id<MTLBuffer> shadowU8Buf = nil;
    size_t shadowCap = 0;

    id<MTLBuffer> groupFillBuf = nil;
    size_t groupFillCap = 0;

    bool ensureInit(id<MTLDevice> dev) {
        if (device == dev && hashPSO && compositePSO && clearPSO) return true;
        device = dev;
        NSError* err = nil;
        NSString* src = [NSString stringWithUTF8String:kOutlineMetalShaderSrc];
        id<MTLLibrary> lib = [device newLibraryWithSource:src options:nil error:&err];
        if (!lib) return false;

        id<MTLFunction> fHash = [lib newFunctionWithName:@"SampleHashKernel"];
        id<MTLFunction> fComp = [lib newFunctionWithName:@"CompositeOutlineKernel"];
        id<MTLFunction> fClear = [lib newFunctionWithName:@"ClearOutputKernel"];
        hashPSO = [device newComputePipelineStateWithFunction:fHash error:&err];
        compositePSO = [device newComputePipelineStateWithFunction:fComp error:&err];
        clearPSO = [device newComputePipelineStateWithFunction:fClear error:&err];
        return hashPSO != nil && compositePSO != nil && clearPSO != nil;
    }

    id<MTLBuffer> ensureShared(__strong id<MTLBuffer>& buf, size_t& cap, size_t need) {
        size_t req = std::max<size_t>(256, need);
        if (!buf || cap < req) {
            buf = [device newBufferWithLength:req options:MTLResourceStorageModeShared];
            cap = req;
        }
        return buf;
    }
};

MetalState& getMetalState() {
    static MetalState s;
    return s;
}

inline uint64_t fnv1aMix(uint64_t h, uint64_t v) {
    h ^= v;
    h *= 1099511628211ULL;
    return h;
}

} // namespace

bool runMetalOutlineAndFill(
    void* mtlCommandQueue,
    const MetalBufferDesc& dst,
    const MetalBufferDesc& src,
    const OutlineParams& params,
    OutlineCache* cache
) {
    if (!mtlCommandQueue || !dst.mtlBuffer || !src.mtlBuffer || dst.width <= 0 || dst.height <= 0) {
        return false;
    }

    @autoreleasepool {
        id<MTLCommandQueue> queue = (__bridge id<MTLCommandQueue>)mtlCommandQueue;
        id<MTLBuffer> dstBuf = (__bridge id<MTLBuffer>)dst.mtlBuffer;
        id<MTLBuffer> srcBuf = (__bridge id<MTLBuffer>)src.mtlBuffer;
        id<MTLDevice> dev = queue.device;
        if (!dev) return false;

        MetalState& st = getMetalState();
        std::lock_guard<std::mutex> lock(st.mutex);
        if (!st.ensureInit(dev)) return false;

        const float p = std::clamp(params.progress, 0.0f, 1.0f);

        // Ultra-fast clear path when progress == 0 (0.04 ms on GPU, zero CPU work!)
        if (p <= 0.0005f) {
            id<MTLCommandBuffer> cb = [queue commandBuffer];
            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setComputePipelineState:st.clearPSO];
            [enc setBuffer:dstBuf offset:0 atIndex:0];
            int info[4] = {dst.width, dst.height, dst.rowFloats, 0};
            [enc setBytes:info length:sizeof(info) atIndex:1];
            MTLSize tg = MTLSizeMake(16, 16, 1);
            MTLSize grid = MTLSizeMake((dst.width + 15) / 16, (dst.height + 15) / 16, 1);
            [enc dispatchThreadgroups:grid threadsPerThreadgroup:tg];
            [enc endEncoding];
            [cb commit];
            [cb waitUntilCompleted];
            return true;
        }

        // 1) Compute 32x32 frame fingerprint directly on GPU (zero 4K CPU download on steady-state frames!)
        const int stepX = std::max(1, src.width / 32);
        const int stepY = std::max(1, src.height / 32);
        const int gridW = (src.width + stepX - 1) / stepX;
        const int gridH = (src.height + stepY - 1) / stepY;
        const size_t nSamples = static_cast<size_t>(gridW) * gridH;
        id<MTLBuffer> hashBuf = st.ensureShared(st.hashBuf, st.hashBufCap, nSamples * sizeof(uint32_t));

        {
            id<MTLCommandBuffer> cb = [queue commandBuffer];
            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setComputePipelineState:st.hashPSO];
            [enc setBuffer:srcBuf offset:0 atIndex:0];
            [enc setBuffer:hashBuf offset:0 atIndex:1];
            HashUniforms hu{src.width, src.height, src.rowFloats, stepX, stepY, gridW, gridH};
            [enc setBytes:&hu length:sizeof(hu) atIndex:2];
            MTLSize tg = MTLSizeMake(8, 8, 1);
            MTLSize grid = MTLSizeMake((gridW + 7) / 8, (gridH + 7) / 8, 1);
            [enc dispatchThreadgroups:grid threadsPerThreadgroup:tg];
            [enc endEncoding];
            [cb commit];
            [cb waitUntilCompleted];
        }

        uint64_t h = 14695981039346656037ULL;
        h = fnv1aMix(h, static_cast<uint64_t>(src.width));
        h = fnv1aMix(h, static_cast<uint64_t>(src.height));
        const uint32_t* samples = static_cast<const uint32_t*>(hashBuf.contents);
        for (size_t i = 0; i < nSamples; ++i) {
            h = fnv1aMix(h, static_cast<uint64_t>(samples[i]));
        }

        // 2) Check cached analysis (ONLY download full frame ONCE when image changes!)
        std::shared_ptr<const CachedAnalysis> analysisPtr =
            cache ? cache->tryGet(h, src.width, src.height, params.remove_bg) : nullptr;

        if (!analysisPtr) {
            // One-time GPU -> shared CPU blit for contour extraction
            const size_t bytesNeeded = static_cast<size_t>(src.height) * src.rowFloats * sizeof(float);
            id<MTLBuffer> rbBuf = st.ensureShared(st.readbackBuf, st.readbackCap, bytesNeeded);
            {
                id<MTLCommandBuffer> cb = [queue commandBuffer];
                id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
                [blit copyFromBuffer:srcBuf sourceOffset:0 toBuffer:rbBuf destinationOffset:0 size:bytesNeeded];
                [blit endEncoding];
                [cb commit];
                [cb waitUntilCompleted];
            }

            // Flip Y into top-down CV_32FC4 for analysis
            cv::Mat topDown(src.height, src.width, CV_32FC4);
            const float* raw = static_cast<const float*>(rbBuf.contents);
            for (int ty = 0; ty < src.height; ++ty) {
                const float* srcRow = raw + static_cast<size_t>(src.height - 1 - ty) * src.rowFloats;
                std::memcpy(topDown.ptr<float>(ty), srcRow, static_cast<size_t>(src.width) * 4 * sizeof(float));
            }

            analysisPtr = analyzeFrameToCache(topDown, h, params.remove_bg);
            if (cache) cache->store(analysisPtr);
        }

        const CachedAnalysis& analysis = *analysisPtr;
        if (analysis.roi.width <= 0 || analysis.roi.height <= 0) {
            // Empty foreground => clear output
            id<MTLCommandBuffer> cb = [queue commandBuffer];
            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setComputePipelineState:st.clearPSO];
            [enc setBuffer:dstBuf offset:0 atIndex:0];
            int info[4] = {dst.width, dst.height, dst.rowFloats, 0};
            [enc setBytes:info length:sizeof(info) atIndex:1];
            MTLSize tg = MTLSizeMake(16, 16, 1);
            MTLSize grid = MTLSizeMake((dst.width + 15) / 16, (dst.height + 15) / 16, 1);
            [enc dispatchThreadgroups:grid threadsPerThreadgroup:tg];
            [enc endEncoding];
            [cb commit];
            [cb waitUntilCompleted];
            return true;
        }

        const int rW = analysis.roi.width;
        const int rH = analysis.roi.height;
        const size_t roiPx = static_cast<size_t>(rW) * rH;

        // Upload compact ROI foreground + group map to GPU ONCE per unique frame
        if (st.cachedHash != h || st.cachedW != src.width || st.cachedH != src.height ||
            st.cachedRemoveBg != params.remove_bg || !st.fgRgba8Buf || !st.groupMapBuf) {
            st.fgRgba8Buf = [dev newBufferWithLength:roiPx * 4 options:MTLResourceStorageModeShared];
            st.groupMapBuf = [dev newBufferWithLength:roiPx * sizeof(int16_t) options:MTLResourceStorageModeShared];

            uint8_t* fgOut = static_cast<uint8_t*>(st.fgRgba8Buf.contents);
            int16_t* gmOut = static_cast<int16_t*>(st.groupMapBuf.contents);
            for (int y = 0; y < rH; ++y) {
                const cv::Vec3f* rgbRow = analysis.roi_straight_rgb.ptr<cv::Vec3f>(y);
                const float* aRow = analysis.roi_alpha.ptr<float>(y);
                const int16_t* gRow = analysis.roi_group_map.ptr<int16_t>(y);
                uint8_t* dFg = fgOut + static_cast<size_t>(y) * rW * 4;
                int16_t* dGm = gmOut + static_cast<size_t>(y) * rW;
                std::memcpy(dGm, gRow, static_cast<size_t>(rW) * sizeof(int16_t));
                for (int x = 0; x < rW; ++x) {
                    dFg[x * 4 + 0] = static_cast<uint8_t>(std::clamp(rgbRow[x][0], 0.0f, 1.0f) * 255.0f + 0.5f);
                    dFg[x * 4 + 1] = static_cast<uint8_t>(std::clamp(rgbRow[x][1], 0.0f, 1.0f) * 255.0f + 0.5f);
                    dFg[x * 4 + 2] = static_cast<uint8_t>(std::clamp(rgbRow[x][2], 0.0f, 1.0f) * 255.0f + 0.5f);
                    dFg[x * 4 + 3] = static_cast<uint8_t>(std::clamp(aRow[x], 0.0f, 1.0f) * 255.0f + 0.5f);
                }
            }
            st.cachedHash = h;
            st.cachedW = src.width;
            st.cachedH = src.height;
            st.cachedRemoveBg = params.remove_bg;
        }

        // 3) Render strokes + unified drop shadow directly into zero-copy shared Metal buffers!
        id<MTLBuffer> strokeBuf = st.ensureShared(st.strokeRgba8Buf, st.strokeCap, roiPx * 4);
        id<MTLBuffer> shadowBuf = st.ensureShared(st.shadowU8Buf, st.shadowCap, roiPx);
        cv::Mat strokeMat(rH, rW, CV_8UC4, strokeBuf.contents, static_cast<size_t>(rW) * 4);
        cv::Mat shadowMat(rH, rW, CV_8UC1, shadowBuf.contents, static_cast<size_t>(rW));

        std::vector<float> groupFill;
        cv::Rect dirtyBox;
        bool hasShadow = false;
        bool hasStrokes = renderStrokesRGBA8(
            analysis, params, groupFill, strokeMat, dirtyBox,
            params.drop_shadow ? &shadowMat : nullptr, &hasShadow
        );

        const int numGroups = static_cast<int>(groupFill.size());
        id<MTLBuffer> gfBuf = st.ensureShared(st.groupFillBuf, st.groupFillCap, std::max(1, numGroups) * sizeof(float));
        if (numGroups > 0) {
            std::memcpy(gfBuf.contents, groupFill.data(), static_cast<size_t>(numGroups) * sizeof(float));
        }

        const bool useGlobalFill = (p >= 0.9995f) || (params.draw_order == DrawOrder::AllTogether) || (numGroups <= 1);
        float globalFill = useGlobalFill ? (p >= 0.9995f ? 1.0f : (numGroups > 0 ? groupFill[0] : 0.0f)) : -1.0f;

        // 4) Single GPU compute dispatch composites shadow + foreground + strokes directly into Resolve's dst Metal buffer!
        {
            id<MTLCommandBuffer> cb = [queue commandBuffer];
            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setComputePipelineState:st.compositePSO];
            [enc setBuffer:dstBuf offset:0 atIndex:0];
            [enc setBuffer:st.fgRgba8Buf offset:0 atIndex:1];
            [enc setBuffer:st.groupMapBuf offset:0 atIndex:2];
            [enc setBuffer:strokeBuf offset:0 atIndex:3];
            [enc setBuffer:gfBuf offset:0 atIndex:4];
            CompositeUniforms cu{
                dst.width, dst.height, dst.rowFloats,
                analysis.roi.x, analysis.roi.y, rW, rH,
                numGroups, hasStrokes ? 1 : 0, hasShadow ? 1 : 0, globalFill
            };
            [enc setBytes:&cu length:sizeof(cu) atIndex:5];
            [enc setBuffer:shadowBuf offset:0 atIndex:6];
            MTLSize tg = MTLSizeMake(16, 16, 1);
            MTLSize grid = MTLSizeMake((dst.width + 15) / 16, (dst.height + 15) / 16, 1);
            [enc dispatchThreadgroups:grid threadsPerThreadgroup:tg];
            [enc endEncoding];
            [cb commit];
            [cb waitUntilCompleted];
        }

        return true;
    }
}

} // namespace simple_outline
