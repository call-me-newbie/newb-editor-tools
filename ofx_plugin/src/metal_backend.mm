#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include "metal_backend.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <unordered_map>

namespace hybrid_deflicker {

namespace {

const char* kMetalShaderSource = R"METAL(
#include <metal_stdlib>
using namespace metal;

struct DownsampleParams {
    int srcW;
    int srcH;
    int srcRowFloats;
    int dstW;
    int dstH;
};

// Anti-aliased 4x4 stratified float4 downsample RGBA32F -> luma float [0..255]
// Eliminates high-frequency texture aliasing (hair, grass, bricks) that otherwise jitters DIS flow.
kernel void DownsampleLumaKernel(
    constant DownsampleParams& p [[buffer(0)]],
    const device float* srcRGBA  [[buffer(1)]],
    device float* dstLuma        [[buffer(2)]],
    uint2 gid                    [[thread_position_in_grid]])
{
    if ((int)gid.x >= p.dstW || (int)gid.y >= p.dstH) return;

    float sx_ratio = float(p.srcW) / float(p.dstW);
    float sy_ratio = float(p.srcH) / float(p.dstH);
    const float3 lumaW = float3(0.2126f, 0.7152f, 0.0722f);

    int xs[4];
    int ys[4];
    for (int i = 0; i < 4; ++i) {
        float off = (float(i) + 0.5f) * 0.25f;
        xs[i] = clamp(int(floor((float(gid.x) + off) * sx_ratio)), 0, p.srcW - 1);
        ys[i] = clamp(int(floor((float(gid.y) + off) * sy_ratio)), 0, p.srcH - 1);
    }

    float3 sum = float3(0.0f);
    for (int j = 0; j < 4; ++j) {
        int r = ys[j] * p.srcRowFloats;
        for (int i = 0; i < 4; ++i) {
            int idx = r + xs[i] * 4;
            sum += clamp(float3(srcRGBA[idx], srcRGBA[idx + 1], srcRGBA[idx + 2]), 0.0f, 1.0f);
        }
    }

    dstLuma[gid.y * p.dstW + gid.x] = dot(sum, lumaW) * (255.0f / 16.0f);
}

inline float4 sampleBilinearFlow4(const device float4* buf, int fw, int fh, float u, float v) {
    float x = clamp(u * float(fw) - 0.5f, 0.0f, float(fw - 1));
    float y = clamp(v * float(fh) - 0.5f, 0.0f, float(fh - 1));
    int x0 = int(floor(x));
    int y0 = int(floor(y));
    int x1 = min(x0 + 1, fw - 1);
    int y1 = min(y0 + 1, fh - 1);
    float wx = x - float(x0);
    float wy = y - float(y0);

    float4 v00 = buf[y0 * fw + x0];
    float4 v10 = buf[y0 * fw + x1];
    float4 v01 = buf[y1 * fw + x0];
    float4 v11 = buf[y1 * fw + x1];
    return mix(mix(v00, v10, wx), mix(v01, v11, wx), wy);
}

inline float3 loadRGBClamped(const device float* img, int w, int h, int rowFloats, int x, int y) {
    int cx = clamp(x, 0, w - 1);
    int cy = clamp(y, 0, h - 1);
    int idx = cy * rowFloats + cx * 4;
    return float3(img[idx], img[idx + 1], img[idx + 2]);
}

inline float3 sampleBilinearRGB(const device float* img, int w, int h, int rowFloats, float sx, float sy) {
    float x = clamp(sx, 0.0f, float(w - 1));
    float y = clamp(sy, 0.0f, float(h - 1));
    int x0 = int(floor(x));
    int y0 = int(floor(y));
    int x1 = min(x0 + 1, w - 1);
    int y1 = min(y0 + 1, h - 1);
    float wx = x - float(x0);
    float wy = y - float(y0);

    int i00 = y0 * rowFloats + x0 * 4;
    int i10 = y0 * rowFloats + x1 * 4;
    int i01 = y1 * rowFloats + x0 * 4;
    int i11 = y1 * rowFloats + x1 * 4;

    float3 c00 = float3(img[i00], img[i00 + 1], img[i00 + 2]);
    float3 c10 = float3(img[i10], img[i10 + 1], img[i10 + 2]);
    float3 c01 = float3(img[i01], img[i01 + 1], img[i01 + 2]);
    float3 c11 = float3(img[i11], img[i11 + 1], img[i11 + 2]);
    return mix(mix(c00, c10, wx), mix(c01, c11, wx), wy);
}

// Crisp overshoot-free Catmull-Rom 4x4 bicubic sampler:
// Preserves fine detail on sub-pixel motion while clamping to the local 2x2 neighborhood
// so bright fairy lights on black sky never get dark ringing halos.
inline float3 sampleBicubicRGB(const device float* img, int w, int h, int rowFloats, float sx, float sy) {
    float x = clamp(sx, 0.0f, float(w - 1));
    float y = clamp(sy, 0.0f, float(h - 1));
    int x0 = int(floor(x));
    int y0 = int(floor(y));
    float tx = x - float(x0);
    float ty = y - float(y0);

    if (tx < 1e-4f && ty < 1e-4f) {
        return loadRGBClamped(img, w, h, rowFloats, x0, y0);
    }

    float tx2 = tx * tx;
    float tx3 = tx2 * tx;
    float wx0 = -0.5f * tx + tx2 - 0.5f * tx3;
    float wx1 =  1.0f - 2.5f * tx2 + 1.5f * tx3;
    float wx2 =  0.5f * tx + 2.0f * tx2 - 1.5f * tx3;
    float wx3 = -0.5f * tx2 + 0.5f * tx3;

    float ty2 = ty * ty;
    float ty3 = ty2 * ty;
    float wy0 = -0.5f * ty + ty2 - 0.5f * ty3;
    float wy1 =  1.0f - 2.5f * ty2 + 1.5f * ty3;
    float wy2 =  0.5f * ty + 2.0f * ty2 - 1.5f * ty3;
    float wy3 = -0.5f * ty2 + 0.5f * ty3;

    int xs[4] = { clamp(x0 - 1, 0, w - 1), x0, min(x0 + 1, w - 1), min(x0 + 2, w - 1) };
    int ys[4] = { clamp(y0 - 1, 0, h - 1), y0, min(y0 + 1, h - 1), min(y0 + 2, h - 1) };
    float wys[4] = { wy0, wy1, wy2, wy3 };

    float3 acc = float3(0.0f);
    float3 min2 = float3(1e30f);
    float3 max2 = float3(-1e30f);

    for (int j = 0; j < 4; ++j) {
        int row = ys[j] * rowFloats;
        int i0 = row + xs[0] * 4;
        int i1 = row + xs[1] * 4;
        int i2 = row + xs[2] * 4;
        int i3 = row + xs[3] * 4;

        float3 c0 = float3(img[i0], img[i0 + 1], img[i0 + 2]);
        float3 c1 = float3(img[i1], img[i1 + 1], img[i1 + 2]);
        float3 c2 = float3(img[i2], img[i2 + 1], img[i2 + 2]);
        float3 c3 = float3(img[i3], img[i3 + 1], img[i3 + 2]);

        if (j == 1 || j == 2) {
            min2 = min(min2, min(c1, c2));
            max2 = max(max2, max(c1, c2));
        }

        float3 rowVal = c0 * wx0 + c1 * wx1 + c2 * wx2 + c3 * wx3;
        acc += rowVal * wys[j];
    }

    return clamp(acc, min2, max2);
}

struct BlendParams {
    int width;
    int height;
    int dstRowFloats;
    int currRowFloats;
    int prev1RowFloats;
    int next1RowFloats;
    int prev2RowFloats;
    int next2RowFloats;
    int flowW;
    int flowH;
    int hasM1;
    int hasP1;
    int hasM2;
    int hasP2;
    int applyStrengthDirectly;
    float strength;
    float deadzoneSq;
};

kernel void MotionCompBlendKernel(
    constant BlendParams& p          [[buffer(0)]],
    const device float* currImg      [[buffer(1)]],
    const device float* prev1Img     [[buffer(2)]],
    const device float* next1Img     [[buffer(3)]],
    const device float* prev2Img     [[buffer(4)]],
    const device float* next2Img     [[buffer(5)]],
    const device float4* m1FwBuf     [[buffer(6)]],
    const device float4* p1FwBuf     [[buffer(7)]],
    const device float4* m2FwBuf     [[buffer(8)]],
    const device float4* p2FwBuf     [[buffer(9)]],
    device float* dstImg             [[buffer(10)]],
    uint2 gid                        [[thread_position_in_grid]])
{
    int x = (int)gid.x;
    int y = (int)gid.y;
    if (x >= p.width || y >= p.height) return;

    int cIdx = y * p.currRowFloats + x * 4;
    float3 cRGB = float3(currImg[cIdx], currImg[cIdx + 1], currImg[cIdx + 2]);
    float cA = currImg[cIdx + 3];

    float u = (float(x) + 0.5f) / float(p.width);
    float v = (float(y) + 0.5f) / float(p.height);

    float3 acc = cRGB;
    float den = 1.0f;

    if (p.hasM1 != 0) {
        float4 fw = sampleBilinearFlow4(m1FwBuf, p.flowW, p.flowH, u, v);
        float fx = fw.x, fy = fw.y, w = fw.z;
        if (fx * fx + fy * fy < p.deadzoneSq) { fx = 0.0f; fy = 0.0f; }
        float3 nRGB = sampleBicubicRGB(prev1Img, p.width, p.height, p.prev1RowFloats, float(x) + fx, float(y) + fy);
        acc += w * nRGB;
        den += w;
    }

    if (p.hasP1 != 0) {
        float4 fw = sampleBilinearFlow4(p1FwBuf, p.flowW, p.flowH, u, v);
        float fx = fw.x, fy = fw.y, w = fw.z;
        if (fx * fx + fy * fy < p.deadzoneSq) { fx = 0.0f; fy = 0.0f; }
        float3 nRGB = sampleBicubicRGB(next1Img, p.width, p.height, p.next1RowFloats, float(x) + fx, float(y) + fy);
        acc += w * nRGB;
        den += w;
    }

    if (p.hasM2 != 0) {
        float4 fw = sampleBilinearFlow4(m2FwBuf, p.flowW, p.flowH, u, v);
        float fx = fw.x, fy = fw.y, w = fw.z;
        if (w > 1e-4f) {
            if (fx * fx + fy * fy < p.deadzoneSq) { fx = 0.0f; fy = 0.0f; }
            float3 nRGB = sampleBilinearRGB(prev2Img, p.width, p.height, p.prev2RowFloats, float(x) + fx, float(y) + fy);
            acc += w * nRGB;
            den += w;
        }
    }

    if (p.hasP2 != 0) {
        float4 fw = sampleBilinearFlow4(p2FwBuf, p.flowW, p.flowH, u, v);
        float fx = fw.x, fy = fw.y, w = fw.z;
        if (w > 1e-4f) {
            if (fx * fx + fy * fy < p.deadzoneSq) { fx = 0.0f; fy = 0.0f; }
            float3 nRGB = sampleBilinearRGB(next2Img, p.width, p.height, p.next2RowFloats, float(x) + fx, float(y) + fy);
            acc += w * nRGB;
            den += w;
        }
    }

    float3 deflick = acc / max(den, 1e-6f);
    float3 outRGB = (p.applyStrengthDirectly != 0) ? mix(cRGB, deflick, p.strength) : deflick;

    int dIdx = y * p.dstRowFloats + x * 4;
    dstImg[dIdx + 0] = outRGB.x;
    dstImg[dIdx + 1] = outRGB.y;
    dstImg[dIdx + 2] = outRGB.z;
    dstImg[dIdx + 3] = cA;
}

struct LowFreqParams {
    int srcW;
    int srcH;
    int currRowFloats;
    int defRowFloats;
    int lowW;
    int lowH;
};

// Box-downsample curr and deflick simultaneously into tiny low-frequency RGB buffers
kernel void DownsampleLowFreqPairKernel(
    constant LowFreqParams& p    [[buffer(0)]],
    const device float* currImg  [[buffer(1)]],
    const device float* defImg   [[buffer(2)]],
    device float4* lowC          [[buffer(3)]],
    device float4* lowD          [[buffer(4)]],
    uint2 gid                    [[thread_position_in_grid]])
{
    int lx = (int)gid.x;
    int ly = (int)gid.y;
    if (lx >= p.lowW || ly >= p.lowH) return;

    float sx_ratio = float(p.srcW) / float(p.lowW);
    float sy_ratio = float(p.srcH) / float(p.lowH);

    int xA = clamp(int(floor((float(lx) + 0.25f) * sx_ratio)), 0, p.srcW - 1);
    int xB = clamp(int(floor((float(lx) + 0.75f) * sx_ratio)), 0, p.srcW - 1);
    int yA = clamp(int(floor((float(ly) + 0.25f) * sy_ratio)), 0, p.srcH - 1);
    int yB = clamp(int(floor((float(ly) + 0.75f) * sy_ratio)), 0, p.srcH - 1);

    int rCA = yA * p.currRowFloats, rCB = yB * p.currRowFloats;
    int rDA = yA * p.defRowFloats,  rDB = yB * p.defRowFloats;

    int iC00 = rCA + xA * 4, iC10 = rCA + xB * 4, iC01 = rCB + xA * 4, iC11 = rCB + xB * 4;
    int iD00 = rDA + xA * 4, iD10 = rDA + xB * 4, iD01 = rDB + xA * 4, iD11 = rDB + xB * 4;

    float3 sumC = float3(currImg[iC00], currImg[iC00 + 1], currImg[iC00 + 2])
                + float3(currImg[iC10], currImg[iC10 + 1], currImg[iC10 + 2])
                + float3(currImg[iC01], currImg[iC01 + 1], currImg[iC01 + 2])
                + float3(currImg[iC11], currImg[iC11 + 1], currImg[iC11 + 2]);
    float3 sumD = float3(defImg[iD00], defImg[iD00 + 1], defImg[iD00 + 2])
                + float3(defImg[iD10], defImg[iD10 + 1], defImg[iD10 + 2])
                + float3(defImg[iD01], defImg[iD01 + 1], defImg[iD01 + 2])
                + float3(defImg[iD11], defImg[iD11 + 1], defImg[iD11 + 2]);

    int outIdx = ly * p.lowW + lx;
    lowC[outIdx] = float4(sumC * 0.25f, 0.0f);
    lowD[outIdx] = float4(sumD * 0.25f, 0.0f);
}

struct BlurParams {
    int width;
    int height;
};

// 5-tap separable binomial Gaussian [1, 4, 6, 4, 1]/16 horizontal pass (both lowC and lowD)
kernel void BlurLowFreqHKernel(
    constant BlurParams& p       [[buffer(0)]],
    const device float4* inC     [[buffer(1)]],
    const device float4* inD     [[buffer(2)]],
    device float4* outC          [[buffer(3)]],
    device float4* outD          [[buffer(4)]],
    uint2 gid                    [[thread_position_in_grid]])
{
    int x = (int)gid.x;
    int y = (int)gid.y;
    if (x >= p.width || y >= p.height) return;

    int row = y * p.width;
    int xm2 = max(x - 2, 0);
    int xm1 = max(x - 1, 0);
    int xp1 = min(x + 1, p.width - 1);
    int xp2 = min(x + 2, p.width - 1);

    outC[row + x] = 0.0625f * inC[row + xm2] + 0.25f * inC[row + xm1] + 0.375f * inC[row + x]
                  + 0.25f * inC[row + xp1] + 0.0625f * inC[row + xp2];
    outD[row + x] = 0.0625f * inD[row + xm2] + 0.25f * inD[row + xm1] + 0.375f * inD[row + x]
                  + 0.25f * inD[row + xp1] + 0.0625f * inD[row + xp2];
}

// 5-tap separable binomial Gaussian [1, 4, 6, 4, 1]/16 vertical pass (both lowC and lowD)
kernel void BlurLowFreqVKernel(
    constant BlurParams& p       [[buffer(0)]],
    const device float4* inC     [[buffer(1)]],
    const device float4* inD     [[buffer(2)]],
    device float4* outC          [[buffer(3)]],
    device float4* outD          [[buffer(4)]],
    uint2 gid                    [[thread_position_in_grid]])
{
    int x = (int)gid.x;
    int y = (int)gid.y;
    if (x >= p.width || y >= p.height) return;

    int ym2 = max(y - 2, 0) * p.width + x;
    int ym1 = max(y - 1, 0) * p.width + x;
    int y0  = y * p.width + x;
    int yp1 = min(y + 1, p.height - 1) * p.width + x;
    int yp2 = min(y + 2, p.height - 1) * p.width + x;

    outC[y0] = 0.0625f * inC[ym2] + 0.25f * inC[ym1] + 0.375f * inC[y0]
             + 0.25f * inC[yp1] + 0.0625f * inC[yp2];
    outD[y0] = 0.0625f * inD[ym2] + 0.25f * inD[ym1] + 0.375f * inD[y0]
             + 0.25f * inD[yp1] + 0.0625f * inD[yp2];
}

struct DetailRestoreParams {
    int width;
    int height;
    int currRowFloats;
    int dstRowFloats;
    int lowW;
    int lowH;
    float strength;
    float keepSharpness;
};

// Illumination-ratio detail restoration + pulsing point-light protection + flicker-selective gating.
// Operates in-place on dstImg (reading deflick at (x,y) and writing final RGB at (x,y), zero races).
kernel void DetailRestoreKernel(
    constant DetailRestoreParams& p [[buffer(0)]],
    const device float* currImg     [[buffer(1)]],
    const device float4* lowC       [[buffer(2)]],
    const device float4* lowD       [[buffer(3)]],
    device float* dstImg            [[buffer(4)]],
    uint2 gid                       [[thread_position_in_grid]])
{
    int x = (int)gid.x;
    int y = (int)gid.y;
    if (x >= p.width || y >= p.height) return;

    int cIdx = y * p.currRowFloats + x * 4;
    int dIdx = y * p.dstRowFloats + x * 4;

    float3 cRGB = float3(currImg[cIdx], currImg[cIdx + 1], currImg[cIdx + 2]);
    float  cA   = currImg[cIdx + 3];
    float3 dRGB = float3(dstImg[dIdx],  dstImg[dIdx + 1],  dstImg[dIdx + 2]);

    float u = (float(x) + 0.5f) / float(p.width);
    float v = (float(y) + 0.5f) / float(p.height);

    float3 lC = sampleBilinearFlow4(lowC, p.lowW, p.lowH, u, v).xyz;
    float3 lD = sampleBilinearFlow4(lowD, p.lowW, p.lowH, u, v).xyz;

    const float3 lumaW = float3(0.2126f, 0.7152f, 0.0722f);
    float lumC  = max(dot(cRGB, lumaW), 0.0f);
    float lumD  = max(dot(dRGB, lumaW), 0.0f);
    float lumLC = max(dot(lC,   lumaW), 0.0f);
    float lumLD = max(dot(lD,   lumaW), 0.0f);

    float rLuma = clamp((lumLD + 0.04f) / (lumLC + 0.04f), 0.35f, 2.2f);
    float3 cSharp = lD + (cRGB - lC) * rLuma;
    cSharp = max(cSharp, min(min(cRGB, dRGB), float3(0.0f)));

    float relFlicker = fabs(lumLD - lumLC) / (max(lumLD, lumLC) + 0.05f);
    float hfDiff = fabs((lumC - lumLC) - (lumD - lumLD));

    float bulbGeneral = smoothstep(0.08f, 0.30f, relFlicker) * smoothstep(0.05f, 0.18f, hfDiff);
    float bulbOff = smoothstep(0.08f, 0.22f, lumD - lumC)
                  * smoothstep(0.28f, 0.08f, lumC)
                  * smoothstep(0.012f, 0.065f, lumLD - lumLC);
    float bulbOn  = smoothstep(0.10f, 0.26f, lumC - lumD)
                  * smoothstep(0.45f, 0.85f, lumC)
                  * smoothstep(0.012f, 0.065f, lumLC - lumLD);
    float bulbMask = clamp(max(bulbGeneral, max(bulbOff, bulbOn)), 0.0f, 1.0f);

    float steadyArea = smoothstep(0.035f, 0.008f, relFlicker)
                     * smoothstep(0.12f, 0.03f, fabs(lumC - lumD));
    float effSharp = mix(p.keepSharpness, 1.0f, steadyArea * min(p.keepSharpness * 2.0f, 1.0f));
    float detailW = effSharp * (1.0f - bulbMask);

    float3 deflickFinal = mix(dRGB, cSharp, detailW);
    float3 outRGB = mix(cRGB, deflickFinal, p.strength);

    dstImg[dIdx + 0] = outRGB.x;
    dstImg[dIdx + 1] = outRGB.y;
    dstImg[dIdx + 2] = outRGB.z;
    dstImg[dIdx + 3] = cA;
}

kernel void CopyBypassKernel(
    constant int& width        [[buffer(0)]],
    constant int& height       [[buffer(1)]],
    constant int& srcRowFloats [[buffer(2)]],
    constant int& dstRowFloats [[buffer(3)]],
    const device float* src    [[buffer(4)]],
    device float* dst          [[buffer(5)]],
    uint2 gid                  [[thread_position_in_grid]])
{
    int x = (int)gid.x;
    int y = (int)gid.y;
    if (x >= width || y >= height) return;
    int s = y * srcRowFloats + x * 4;
    int d = y * dstRowFloats + x * 4;
    dst[d + 0] = src[s + 0];
    dst[d + 1] = src[s + 1];
    dst[d + 2] = src[s + 2];
    dst[d + 3] = src[s + 3];
}
)METAL";

struct MetalPipelines {
    id<MTLComputePipelineState> downsample = nil;
    id<MTLComputePipelineState> blend = nil;
    id<MTLComputePipelineState> lowDownsample = nil;
    id<MTLComputePipelineState> blurH = nil;
    id<MTLComputePipelineState> blurV = nil;
    id<MTLComputePipelineState> detailRestore = nil;
    id<MTLComputePipelineState> bypass = nil;
};

std::mutex gPipelineMutex;
std::unordered_map<void*, MetalPipelines> gPipelinesByDevice;

bool getPipelines(id<MTLDevice> device, MetalPipelines& out) {
    std::lock_guard<std::mutex> lock(gPipelineMutex);
    void* key = (void*)device;
    auto it = gPipelinesByDevice.find(key);
    if (it != gPipelinesByDevice.end()) {
        out = it->second;
        return true;
    }

    NSError* err = nil;
    MTLCompileOptions* opts = [[MTLCompileOptions alloc] init];
#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED >= 150000
    if (@available(macOS 15.0, *)) {
        opts.mathMode = MTLMathModeFast;
    } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        opts.fastMathEnabled = YES;
#pragma clang diagnostic pop
    }
#else
    opts.fastMathEnabled = YES;
#endif

    id<MTLLibrary> lib = [device newLibraryWithSource:@(kMetalShaderSource) options:opts error:&err];
    [opts release];
    if (!lib) {
        std::fprintf(stderr, "SimpleDeflicker Metal compile error: %s\n",
                     err ? err.localizedDescription.UTF8String : "unknown");
        return false;
    }

    auto makePipeline = [&](NSString* name) -> id<MTLComputePipelineState> {
        id<MTLFunction> fn = [lib newFunctionWithName:name];
        if (!fn) return nil;
        NSError* pErr = nil;
        id<MTLComputePipelineState> ps = [device newComputePipelineStateWithFunction:fn error:&pErr];
        [fn release];
        if (!ps) {
            std::fprintf(stderr, "SimpleDeflicker Metal pipeline error (%s): %s\n",
                         name.UTF8String, pErr ? pErr.localizedDescription.UTF8String : "unknown");
        }
        return ps;
    };

    MetalPipelines p;
    p.downsample    = makePipeline(@"DownsampleLumaKernel");
    p.blend         = makePipeline(@"MotionCompBlendKernel");
    p.lowDownsample = makePipeline(@"DownsampleLowFreqPairKernel");
    p.blurH         = makePipeline(@"BlurLowFreqHKernel");
    p.blurV         = makePipeline(@"BlurLowFreqVKernel");
    p.detailRestore = makePipeline(@"DetailRestoreKernel");
    p.bypass        = makePipeline(@"CopyBypassKernel");
    [lib release];

    if (!p.downsample || !p.blend || !p.lowDownsample || !p.blurH || !p.blurV || !p.detailRestore || !p.bypass) {
        return false;
    }

    gPipelinesByDevice[key] = p;
    out = p;
    return true;
}

struct DownsampleParamsCPU {
    int srcW;
    int srcH;
    int srcRowFloats;
    int dstW;
    int dstH;
};

struct BlendParamsCPU {
    int width;
    int height;
    int dstRowFloats;
    int currRowFloats;
    int prev1RowFloats;
    int next1RowFloats;
    int prev2RowFloats;
    int next2RowFloats;
    int flowW;
    int flowH;
    int hasM1;
    int hasP1;
    int hasM2;
    int hasP2;
    int applyStrengthDirectly;
    float strength;
    float deadzoneSq;
};

struct LowFreqParamsCPU {
    int srcW;
    int srcH;
    int currRowFloats;
    int defRowFloats;
    int lowW;
    int lowH;
};

struct BlurParamsCPU {
    int width;
    int height;
};

struct DetailRestoreParamsCPU {
    int width;
    int height;
    int currRowFloats;
    int dstRowFloats;
    int lowW;
    int lowH;
    float strength;
    float keepSharpness;
};

} // namespace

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
) {
    if (!metalCmdQueue || !dst.mtlBuffer || !curr.mtlBuffer || curr.width <= 0 || curr.height <= 0) {
        return false;
    }

    @autoreleasepool {
        id<MTLCommandQueue> queue = static_cast<id<MTLCommandQueue>>(metalCmdQueue);
        id<MTLDevice> device = queue.device;
        if (!device) return false;

        MetalPipelines pipes;
        if (!getPipelines(device, pipes)) return false;

        id<MTLBuffer> currBuf = static_cast<id<MTLBuffer>>(curr.mtlBuffer);
        id<MTLBuffer> dstBuf = static_cast<id<MTLBuffer>>(dst.mtlBuffer);

        const bool hasM1 = prev1 && prev1->mtlBuffer && prev1->width == curr.width && prev1->height == curr.height;
        const bool hasP1 = next1 && next1->mtlBuffer && next1->width == curr.width && next1->height == curr.height;
        const bool wantHeavy = (params.mode == FlickerMode::Heavy);
        const bool hasM2 = wantHeavy && hasM1 && prev2 && prev2->mtlBuffer && prev2->width == curr.width && prev2->height == curr.height;
        const bool hasP2 = wantHeavy && hasP1 && next2 && next2->mtlBuffer && next2->width == curr.width && next2->height == curr.height;

        if (params.strength <= 1e-5f || (!hasM1 && !hasP1)) {
            id<MTLCommandBuffer> cmdBuf = [queue commandBuffer];
            id<MTLComputeCommandEncoder> enc = [cmdBuf computeCommandEncoder];
            [enc setComputePipelineState:pipes.bypass];
            int w = curr.width, h = curr.height, sr = curr.rowFloats, dr = dst.rowFloats;
            [enc setBytes:&w length:sizeof(int) atIndex:0];
            [enc setBytes:&h length:sizeof(int) atIndex:1];
            [enc setBytes:&sr length:sizeof(int) atIndex:2];
            [enc setBytes:&dr length:sizeof(int) atIndex:3];
            [enc setBuffer:currBuf offset:0 atIndex:4];
            [enc setBuffer:dstBuf offset:0 atIndex:5];
            MTLSize tg = MTLSizeMake(16, 16, 1);
            MTLSize grid = MTLSizeMake((w + 15) / 16, (h + 15) / 16, 1);
            [enc dispatchThreadgroups:grid threadsPerThreadgroup:tg];
            [enc endEncoding];
            [cmdBuf commit];
            return true;
        }

        int flowW = 0, flowH = 0;
        computeFlowDims(curr.width, curr.height, params.flow_width, flowW, flowH);
        const size_t fPixels = static_cast<size_t>(flowW) * static_cast<size_t>(flowH);
        const size_t lumaBytes = fPixels * sizeof(float);

        // Shared tiny 640x480 luma buffers (zero-copy on Apple Silicon unified memory)
        id<MTLBuffer> lumaCurr = [device newBufferWithLength:lumaBytes options:MTLResourceStorageModeShared];
        id<MTLBuffer> lumaM1   = hasM1 ? [device newBufferWithLength:lumaBytes options:MTLResourceStorageModeShared] : nil;
        id<MTLBuffer> lumaP1   = hasP1 ? [device newBufferWithLength:lumaBytes options:MTLResourceStorageModeShared] : nil;
        id<MTLBuffer> lumaM2   = hasM2 ? [device newBufferWithLength:lumaBytes options:MTLResourceStorageModeShared] : nil;
        id<MTLBuffer> lumaP2   = hasP2 ? [device newBufferWithLength:lumaBytes options:MTLResourceStorageModeShared] : nil;

        // Step 1: Anti-aliased 4x4 GPU downsample into tiny luma buffers (~0.8-1.2 ms total)
        {
            id<MTLCommandBuffer> cmdBuf = [queue commandBuffer];
            id<MTLComputeCommandEncoder> enc = [cmdBuf computeCommandEncoder];
            [enc setComputePipelineState:pipes.downsample];
            MTLSize tg = MTLSizeMake(16, 16, 1);
            MTLSize grid = MTLSizeMake((flowW + 15) / 16, (flowH + 15) / 16, 1);

            auto encodeDS = [&](const MetalBufferDesc& src, id<MTLBuffer> dstLuma) {
                DownsampleParamsCPU dp{src.width, src.height, src.rowFloats, flowW, flowH};
                [enc setBytes:&dp length:sizeof(dp) atIndex:0];
                [enc setBuffer:static_cast<id<MTLBuffer>>(src.mtlBuffer) offset:0 atIndex:1];
                [enc setBuffer:dstLuma offset:0 atIndex:2];
                [enc dispatchThreadgroups:grid threadsPerThreadgroup:tg];
            };

            encodeDS(curr, lumaCurr);
            if (hasM1) encodeDS(*prev1, lumaM1);
            if (hasP1) encodeDS(*next1, lumaP1);
            if (hasM2) encodeDS(*prev2, lumaM2);
            if (hasP2) encodeDS(*next2, lumaP2);

            [enc endEncoding];
            [cmdBuf commit];
            [cmdBuf waitUntilCompleted];
        }

        // Step 2: Cached Hybrid Fine + Half-Coarse DIS optical flow (+ chained composition in Heavy mode)
        LumaWindow lWin;
        lWin.curr = cv::Mat(flowH, flowW, CV_32FC1, lumaCurr.contents);
        if (hasM1) lWin.prev1 = cv::Mat(flowH, flowW, CV_32FC1, lumaM1.contents);
        if (hasP1) lWin.next1 = cv::Mat(flowH, flowW, CV_32FC1, lumaP1.contents);
        if (hasM2) lWin.prev2 = cv::Mat(flowH, flowW, CV_32FC1, lumaM2.contents);
        if (hasP2) lWin.next2 = cv::Mat(flowH, flowW, CV_32FC1, lumaP2.contents);

        ComputedFlowMaps fm = computeFlowMapsFromLuma(lWin, curr.width, curr.height, params, cache);

        [lumaCurr release];
        if (lumaM1) [lumaM1 release];
        if (lumaP1) [lumaP1 release];
        if (lumaM2) [lumaM2 release];
        if (lumaP2) [lumaP2 release];

        // Step 3: Single command buffer for bicubic GPU warp/blend + detail-preserving sharpness restore
        const size_t fwBytes = fPixels * sizeof(float) * 4;
        id<MTLBuffer> dummy = [device newBufferWithLength:16 options:MTLResourceStorageModeShared];
        id<MTLBuffer> m1Buf = (fm.has_m1 && !fm.m1_fw.empty())
            ? [device newBufferWithBytes:fm.m1_fw.data length:fwBytes options:MTLResourceStorageModeShared]
            : [dummy retain];
        id<MTLBuffer> p1Buf = (fm.has_p1 && !fm.p1_fw.empty())
            ? [device newBufferWithBytes:fm.p1_fw.data length:fwBytes options:MTLResourceStorageModeShared]
            : [dummy retain];
        id<MTLBuffer> m2Buf = (fm.has_m2 && !fm.m2_fw.empty())
            ? [device newBufferWithBytes:fm.m2_fw.data length:fwBytes options:MTLResourceStorageModeShared]
            : [dummy retain];
        id<MTLBuffer> p2Buf = (fm.has_p2 && !fm.p2_fw.empty())
            ? [device newBufferWithBytes:fm.p2_fw.data length:fwBytes options:MTLResourceStorageModeShared]
            : [dummy retain];

        const float keepSharp = std::clamp(params.keep_sharpness, 0.0f, 1.0f);
        const bool doDetailRestore = (keepSharp > 1e-4f);

        BlendParamsCPU bp{};
        bp.width = curr.width;
        bp.height = curr.height;
        bp.dstRowFloats = dst.rowFloats;
        bp.currRowFloats = curr.rowFloats;
        bp.prev1RowFloats = hasM1 ? prev1->rowFloats : curr.rowFloats;
        bp.next1RowFloats = hasP1 ? next1->rowFloats : curr.rowFloats;
        bp.prev2RowFloats = hasM2 ? prev2->rowFloats : curr.rowFloats;
        bp.next2RowFloats = hasP2 ? next2->rowFloats : curr.rowFloats;
        bp.flowW = flowW;
        bp.flowH = flowH;
        bp.hasM1 = fm.has_m1 ? 1 : 0;
        bp.hasP1 = fm.has_p1 ? 1 : 0;
        bp.hasM2 = fm.has_m2 ? 1 : 0;
        bp.hasP2 = fm.has_p2 ? 1 : 0;
        bp.applyStrengthDirectly = doDetailRestore ? 0 : 1;
        bp.strength = std::clamp(params.strength, 0.0f, 1.0f);
        bp.deadzoneSq = params.deadzone_px * params.deadzone_px;

        MTLSize tg = MTLSizeMake(16, 16, 1);
        MTLSize fullGrid = MTLSizeMake((curr.width + 15) / 16, (curr.height + 15) / 16, 1);

        id<MTLCommandBuffer> cmdBuf = [queue commandBuffer];

        // Pass 3a: Bicubic motion-compensated temporal average -> dstBuf
        {
            id<MTLComputeCommandEncoder> enc = [cmdBuf computeCommandEncoder];
            [enc setComputePipelineState:pipes.blend];
            [enc setBytes:&bp length:sizeof(bp) atIndex:0];
            [enc setBuffer:currBuf offset:0 atIndex:1];
            [enc setBuffer:(hasM1 ? static_cast<id<MTLBuffer>>(prev1->mtlBuffer) : currBuf) offset:0 atIndex:2];
            [enc setBuffer:(hasP1 ? static_cast<id<MTLBuffer>>(next1->mtlBuffer) : currBuf) offset:0 atIndex:3];
            [enc setBuffer:(hasM2 ? static_cast<id<MTLBuffer>>(prev2->mtlBuffer) : currBuf) offset:0 atIndex:4];
            [enc setBuffer:(hasP2 ? static_cast<id<MTLBuffer>>(next2->mtlBuffer) : currBuf) offset:0 atIndex:5];
            [enc setBuffer:m1Buf offset:0 atIndex:6];
            [enc setBuffer:p1Buf offset:0 atIndex:7];
            [enc setBuffer:m2Buf offset:0 atIndex:8];
            [enc setBuffer:p2Buf offset:0 atIndex:9];
            [enc setBuffer:dstBuf offset:0 atIndex:10];
            [enc dispatchThreadgroups:fullGrid threadsPerThreadgroup:tg];
            [enc endEncoding];
        }

        // Pass 3b-3e: Low-res illumination pyramid + detail-preserving sharpness restore in-place on dstBuf
        if (doDetailRestore) {
            int lowW = 0, lowH = 0;
            computeLowFreqDims(curr.width, curr.height, lowW, lowH);
            const size_t lowBytes = static_cast<size_t>(lowW) * static_cast<size_t>(lowH) * sizeof(float) * 4;
            MTLSize lowGrid = MTLSizeMake((lowW + 15) / 16, (lowH + 15) / 16, 1);

            id<MTLBuffer> lowC = [device newBufferWithLength:lowBytes options:MTLResourceStorageModePrivate];
            id<MTLBuffer> lowD = [device newBufferWithLength:lowBytes options:MTLResourceStorageModePrivate];
            id<MTLBuffer> tmpC = [device newBufferWithLength:lowBytes options:MTLResourceStorageModePrivate];
            id<MTLBuffer> tmpD = [device newBufferWithLength:lowBytes options:MTLResourceStorageModePrivate];

            if (lowC && lowD && tmpC && tmpD) {
                {
                    LowFreqParamsCPU lp{curr.width, curr.height, curr.rowFloats, dst.rowFloats, lowW, lowH};
                    id<MTLComputeCommandEncoder> enc = [cmdBuf computeCommandEncoder];
                    [enc setComputePipelineState:pipes.lowDownsample];
                    [enc setBytes:&lp length:sizeof(lp) atIndex:0];
                    [enc setBuffer:currBuf offset:0 atIndex:1];
                    [enc setBuffer:dstBuf offset:0 atIndex:2];
                    [enc setBuffer:lowC offset:0 atIndex:3];
                    [enc setBuffer:lowD offset:0 atIndex:4];
                    [enc dispatchThreadgroups:lowGrid threadsPerThreadgroup:tg];
                    [enc endEncoding];
                }
                {
                    BlurParamsCPU bpp{lowW, lowH};
                    id<MTLComputeCommandEncoder> enc = [cmdBuf computeCommandEncoder];
                    [enc setComputePipelineState:pipes.blurH];
                    [enc setBytes:&bpp length:sizeof(bpp) atIndex:0];
                    [enc setBuffer:lowC offset:0 atIndex:1];
                    [enc setBuffer:lowD offset:0 atIndex:2];
                    [enc setBuffer:tmpC offset:0 atIndex:3];
                    [enc setBuffer:tmpD offset:0 atIndex:4];
                    [enc dispatchThreadgroups:lowGrid threadsPerThreadgroup:tg];
                    [enc endEncoding];
                }
                {
                    BlurParamsCPU bpp{lowW, lowH};
                    id<MTLComputeCommandEncoder> enc = [cmdBuf computeCommandEncoder];
                    [enc setComputePipelineState:pipes.blurV];
                    [enc setBytes:&bpp length:sizeof(bpp) atIndex:0];
                    [enc setBuffer:tmpC offset:0 atIndex:1];
                    [enc setBuffer:tmpD offset:0 atIndex:2];
                    [enc setBuffer:lowC offset:0 atIndex:3];
                    [enc setBuffer:lowD offset:0 atIndex:4];
                    [enc dispatchThreadgroups:lowGrid threadsPerThreadgroup:tg];
                    [enc endEncoding];
                }
                {
                    DetailRestoreParamsCPU drp{
                        curr.width, curr.height, curr.rowFloats, dst.rowFloats,
                        lowW, lowH, bp.strength, keepSharp
                    };
                    id<MTLComputeCommandEncoder> enc = [cmdBuf computeCommandEncoder];
                    [enc setComputePipelineState:pipes.detailRestore];
                    [enc setBytes:&drp length:sizeof(drp) atIndex:0];
                    [enc setBuffer:currBuf offset:0 atIndex:1];
                    [enc setBuffer:lowC offset:0 atIndex:2];
                    [enc setBuffer:lowD offset:0 atIndex:3];
                    [enc setBuffer:dstBuf offset:0 atIndex:4];
                    [enc dispatchThreadgroups:fullGrid threadsPerThreadgroup:tg];
                    [enc endEncoding];
                }
            }

            if (lowC) [lowC release];
            if (lowD) [lowD release];
            if (tmpC) [tmpC release];
            if (tmpD) [tmpD release];
        }

        [cmdBuf commit];

        [m1Buf release];
        [p1Buf release];
        [m2Buf release];
        [p2Buf release];
        [dummy release];
        return true;
    }
}

} // namespace hybrid_deflicker
