#import "showcase_metal.hpp"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <algorithm>
#include <mutex>

namespace simple_showcase {

namespace {

static const char* kShowcaseMetalShaderSrc = R"(
#include <metal_stdlib>
using namespace metal;

struct ShowcaseSubSampleGPU {
    float cx;
    float cy;
    float halfW;
    float halfH;
    float cornerRadius;
    float cardOpacity;
    float borderTrace;
    float borderOpacity;
};

struct ShowcaseUniformsGPU {
    int width;
    int height;
    int srcRowFloats;
    int dstRowFloats;

    float srcX1;
    float srcY1;
    float srcW;
    float srcH;

    float borderPx;
    float borderR;
    float borderG;
    float borderB;

    float shadowStrength;
    float shadowOffsetY;
    float shadowTightSigma;
    float shadowWideSigma;

    float focal;
    float sinTilt;
    float cosTilt;
    float bgOpacity;

    float bgDim;
    int bgStyle;
    int blurW;
    int blurH;

    int mbSamples;
    int padA;
    int padB;
    int padC;

    ShowcaseSubSampleGPU samples[7];
};

inline float4 fetchSrcTopDown(const device float* src, int W, int H, int rowFloats, int tx, int ty) {
    int cx = clamp(tx, 0, W - 1);
    int cy = clamp(ty, 0, H - 1);
    int fy = H - 1 - cy;
    int idx = fy * rowFloats + cx * 4;
    return float4(src[idx + 0], src[idx + 1], src[idx + 2], src[idx + 3]);
}

inline float4 sampleSrcBilinear(const device float* src, int W, int H, int rowFloats, float sx, float sy) {
    sx = clamp(sx, 0.0f, (float)(W - 1));
    sy = clamp(sy, 0.0f, (float)(H - 1));
    int x0 = (int)floor(sx);
    int y0 = (int)floor(sy);
    int x1 = min(x0 + 1, W - 1);
    int y1 = min(y0 + 1, H - 1);
    float fx = sx - (float)x0;
    float fy = sy - (float)y0;
    float4 c00 = fetchSrcTopDown(src, W, H, rowFloats, x0, y0);
    float4 c10 = fetchSrcTopDown(src, W, H, rowFloats, x1, y0);
    float4 c01 = fetchSrcTopDown(src, W, H, rowFloats, x0, y1);
    float4 c11 = fetchSrcTopDown(src, W, H, rowFloats, x1, y1);
    return mix(mix(c00, c10, fx), mix(c01, c11, fx), fy);
}

inline float4 sampleBlurBilinear(const device float4* buf, int W, int H, float sx, float sy) {
    sx = clamp(sx, 0.0f, (float)(W - 1));
    sy = clamp(sy, 0.0f, (float)(H - 1));
    int x0 = (int)floor(sx);
    int y0 = (int)floor(sy);
    int x1 = min(x0 + 1, W - 1);
    int y1 = min(y0 + 1, H - 1);
    float fx = sx - (float)x0;
    float fy = sy - (float)y0;
    float4 c00 = buf[y0 * W + x0];
    float4 c10 = buf[y0 * W + x1];
    float4 c01 = buf[y1 * W + x0];
    float4 c11 = buf[y1 * W + x1];
    return mix(mix(c00, c10, fx), mix(c01, c11, fx), fy);
}

inline float roundedBoxSDF(float2 p, float2 halfExt, float r) {
    float2 q = abs(p) - (halfExt - float2(r));
    return length(max(q, float2(0.0f))) + min(max(q.x, q.y), 0.0f) - r;
}

inline float2 roundedBoxPerimPos(float lx, float ly, float halfW, float halfH, float r) {
    constexpr float kHalfPi = 1.57079633f;
    constexpr float kPi = 3.14159265f;
    float iw = max(0.0f, halfW - r);
    float ih = max(0.0f, halfH - r);
    float arc = kHalfPi * r;
    float s1 = 2.0f * iw;
    float s2 = s1 + arc;
    float s3 = s2 + 2.0f * ih;
    float s4 = s3 + arc;
    float s5 = s4 + 2.0f * iw;
    float s6 = s5 + arc;
    float s7 = s6 + 2.0f * ih;
    float tot = max(1.0f, s7 + arc);

    float pos = 0.0f;
    if (lx > iw && ly < -ih) {
        pos = s1 + r * clamp(atan2(ly + ih, lx - iw) + kHalfPi, 0.0f, kHalfPi);
    } else if (lx > iw && ly > ih) {
        pos = s3 + r * clamp(atan2(ly - ih, lx - iw), 0.0f, kHalfPi);
    } else if (lx < -iw && ly > ih) {
        pos = s5 + r * clamp(atan2(ly - ih, lx + iw) - kHalfPi, 0.0f, kHalfPi);
    } else if (lx < -iw && ly < -ih) {
        pos = s7 + r * clamp(atan2(ly + ih, lx + iw) + kPi, 0.0f, kHalfPi);
    } else {
        float distX = halfW - fabs(lx);
        float distY = halfH - fabs(ly);
        if (distY <= distX) {
            pos = (ly <= 0.0f) ? clamp(lx + iw, 0.0f, 2.0f * iw) : (s4 + clamp(iw - lx, 0.0f, 2.0f * iw));
        } else {
            pos = (lx >= 0.0f) ? (s2 + clamp(ly + ih, 0.0f, 2.0f * ih)) : (s6 + clamp(ih - ly, 0.0f, 2.0f * ih));
        }
    }
    return float2(pos, tot);
}

kernel void DownsampleBlurSrcKernel(
    const device float* src              [[buffer(0)]],
    device float4* dstBlur               [[buffer(1)]],
    constant ShowcaseUniformsGPU& u      [[buffer(2)]],
    uint2 gid                            [[thread_position_in_grid]])
{
    int bx = (int)gid.x;
    int by = (int)gid.y;
    if (bx >= u.blurW || by >= u.blurH) return;

    float cellW = u.srcW / (float)u.blurW;
    float cellH = u.srcH / (float)u.blurH;
    float baseX = u.srcX1 + (float)bx * cellW;
    float baseY = u.srcY1 + (float)by * cellH;

    float4 acc = float4(0.0f);
    for (int sy = 0; sy < 4; ++sy) {
        float py = baseY + ((float)sy + 0.5f) * (cellH * 0.25f);
        for (int sx = 0; sx < 4; ++sx) {
            float px = baseX + ((float)sx + 0.5f) * (cellW * 0.25f);
            acc += sampleSrcBilinear(src, u.width, u.height, u.srcRowFloats, px, py);
        }
    }
    dstBlur[by * u.blurW + bx] = acc * (1.0f / 16.0f);
}

kernel void BlurHorizKernel(
    const device float4* src             [[buffer(0)]],
    device float4* dst                   [[buffer(1)]],
    constant int2& dims                  [[buffer(2)]],
    uint2 gid                            [[thread_position_in_grid]])
{
    int x = (int)gid.x;
    int y = (int)gid.y;
    if (x >= dims.x || y >= dims.y) return;

    float4 sum = float4(0.0f);
    float wSum = 0.0f;
    constexpr int R = 10;
    constexpr float inv2Sig2 = 1.0f / (2.0f * 5.8f * 5.8f);
    for (int dx = -R; dx <= R; ++dx) {
        int sx = clamp(x + dx, 0, dims.x - 1);
        float w = exp(-(float)(dx * dx) * inv2Sig2);
        sum += src[y * dims.x + sx] * w;
        wSum += w;
    }
    dst[y * dims.x + x] = sum / wSum;
}

kernel void BlurVertKernel(
    const device float4* src             [[buffer(0)]],
    device float4* dst                   [[buffer(1)]],
    constant int2& dims                  [[buffer(2)]],
    uint2 gid                            [[thread_position_in_grid]])
{
    int x = (int)gid.x;
    int y = (int)gid.y;
    if (x >= dims.x || y >= dims.y) return;

    float4 sum = float4(0.0f);
    float wSum = 0.0f;
    constexpr int R = 10;
    constexpr float inv2Sig2 = 1.0f / (2.0f * 5.8f * 5.8f);
    for (int dy = -R; dy <= R; ++dy) {
        int sy = clamp(y + dy, 0, dims.y - 1);
        float w = exp(-(float)(dy * dy) * inv2Sig2);
        sum += src[sy * dims.x + x] * w;
        wSum += w;
    }
    dst[y * dims.x + x] = sum / wSum;
}

kernel void ShowcaseCompositeKernel(
    device float* dst                    [[buffer(0)]],
    const device float* src              [[buffer(1)]],
    const device float4* blurBg          [[buffer(2)]],
    constant ShowcaseUniformsGPU& u      [[buffer(3)]],
    uint2 gid                            [[thread_position_in_grid]])
{
    int x = (int)gid.x;
    int y = (int)gid.y;
    if (x >= u.width || y >= u.height) return;

    int ty = u.height - 1 - y;
    int dstIdx = y * u.dstRowFloats + x * 4;

    if (u.mbSamples == 1 && u.samples[0].cardOpacity <= 0.001f && u.samples[0].borderOpacity <= 0.001f && u.bgOpacity <= 0.001f) {
        dst[dstIdx + 0] = 0.0f; dst[dstIdx + 1] = 0.0f; dst[dstIdx + 2] = 0.0f; dst[dstIdx + 3] = 0.0f;
        return;
    }

    float nx = ((float)x + 0.5f) / (float)u.width;
    float ny = ((float)ty + 0.5f) / (float)u.height;

    // 1) Background layer (premultiplied RGBA)
    float4 bg = float4(0.0f);
    if (u.bgStyle == 0) {
        float4 bc = sampleBlurBilinear(blurBg, u.blurW, u.blurH, nx * (float)(u.blurW - 1), ny * (float)(u.blurH - 1));
        float bAlpha = max(0.001f, bc.w);
        float3 col = clamp(bc.xyz / bAlpha, 0.0f, 1.0f);
        float lum = dot(col, float3(0.299f, 0.587f, 0.114f));
        col = clamp(float3(lum) + (col - float3(lum)) * 1.22f, 0.0f, 1.0f);
        float2 v = (float2(nx, ny) - float2(0.5f)) * 2.0f;
        float vig = 1.0f - 0.24f * clamp(0.55f * dot(v, v), 0.0f, 1.0f);
        float dimMul = (1.0f - 0.80f * u.bgDim) * vig;
        bg = float4(col * dimMul * u.bgOpacity, u.bgOpacity);
    } else if (u.bgStyle == 1) {
        float2 v = (float2(nx, ny) - float2(0.5f)) * 2.0f;
        float t = clamp(length(v) * 0.72f, 0.0f, 1.0f);
        float baseBright = 1.0f - 0.55f * u.bgDim;
        float3 col = mix(float3(0.115f, 0.135f, 0.185f), float3(0.042f, 0.052f, 0.078f), t) * baseBright;
        bg = float4(col * u.bgOpacity, u.bgOpacity);
    } else if (u.bgStyle == 2) {
        float2 v = (float2(nx, ny) - float2(0.35f, 0.30f)) * 1.8f;
        float t = clamp(length(v) * 0.78f, 0.0f, 1.0f);
        float baseBright = 1.0f - 0.50f * u.bgDim;
        float3 col = mix(float3(0.240f, 0.160f, 0.110f), float3(0.055f, 0.058f, 0.088f), t) * baseBright;
        bg = float4(col * u.bgOpacity, u.bgOpacity);
    } else {
        bg = float4(0.0f, 0.0f, 0.0f, u.bgDim * u.bgOpacity);
    }

    // 2) Multi-sample directional/zoom Motion Blur loop (1 sample when static -> 7 samples when animating!)
    float4 acc = float4(0.0f);
    int nSamp = max(1, u.mbSamples);
    for (int sIdx = 0; sIdx < nSamp; ++sIdx) {
        ShowcaseSubSampleGPU ss = u.samples[sIdx];
        float dx = (float)x + 0.5f - ss.cx;
        float dy = (float)ty + 0.5f - ss.cy;
        float denom = dx * u.sinTilt + u.focal * u.cosTilt;
        if (denom <= 1.0f || (ss.cardOpacity <= 0.001f && ss.borderOpacity <= 0.001f)) {
            acc += bg;
            continue;
        }

        float invDenom = u.focal / denom;
        float lx = dx * invDenom;
        float ly = dy * (invDenom * u.cosTilt);
        float aaW = clamp(0.85f * invDenom, 0.65f, 1.8f);

        float2 halfExt = float2(ss.halfW, ss.halfH);
        float sdf = roundedBoxSDF(float2(lx, ly), halfExt, ss.cornerRadius);
        float cardMask = 1.0f - smoothstep(-aaW, aaW, sdf);
        float borderOuter = (u.borderPx > 0.05f)
            ? (1.0f - smoothstep(u.borderPx - aaW, u.borderPx + aaW, sdf))
            : cardMask;
        float borderMask = clamp(borderOuter - cardMask, 0.0f, 1.0f);

        float shA = 0.0f;
        if (u.shadowStrength > 0.001f && ss.cardOpacity > 0.001f && borderOuter < 0.999f) {
            float dSh = roundedBoxSDF(float2(lx, ly - u.shadowOffsetY), halfExt, ss.cornerRadius);
            float posD = max(0.0f, dSh);
            float sTight = exp(-(posD * posD) / (2.0f * u.shadowTightSigma * u.shadowTightSigma));
            float sWide  = exp(-(posD * posD) / (2.0f * u.shadowWideSigma * u.shadowWideSigma));
            shA = u.shadowStrength * ss.cardOpacity * (0.42f * sTight + 0.40f * sWide) * (1.0f - borderOuter);
        }

        float invSh = 1.0f - shA;
        float4 cur = float4(bg.xyz * invSh, clamp(shA + bg.w * invSh, 0.0f, 1.0f));

        if (borderOuter > 0.001f) {
            float4 fg = float4(0.0f);
            if (cardMask > 0.001f && ss.cardOpacity > 0.001f) {
                float uCoord = clamp((lx + ss.halfW) / (2.0f * ss.halfW), 0.0f, 1.0f);
                float vCoord = clamp((ly + ss.halfH) / (2.0f * ss.halfH), 0.0f, 1.0f);
                float sx = u.srcX1 + uCoord * (u.srcW - 1.0f);
                float sy = u.srcY1 + vCoord * (u.srcH - 1.0f);
                float4 px = sampleSrcBilinear(src, u.width, u.height, u.srcRowFloats, sx, sy);
                float pa = clamp(px.w, 0.0f, 1.0f);
                float maxRgb = max(px.x, max(px.y, px.z));
                float3 straight = (pa > 0.004f && maxRgb <= pa + 0.02f) ? clamp(px.xyz / pa, 0.0f, 1.0f) : clamp(px.xyz, 0.0f, 1.0f);
                float ca = pa * cardMask * ss.cardOpacity;
                fg += float4(straight * ca, ca);
            }
            if (borderMask > 0.001f && ss.borderOpacity > 0.001f) {
                float traceVis = 1.0f;
                float tipBoost = 0.0f;
                if (ss.borderTrace < 0.999f) {
                    if (ss.borderTrace <= 0.001f) {
                        traceVis = 0.0f;
                    } else {
                        float2 pp = roundedBoxPerimPos(lx, ly, ss.halfW, ss.halfH, ss.cornerRadius);
                        float headPx = ss.borderTrace * pp.y;
                        traceVis = 1.0f - smoothstep(headPx - 4.0f, headPx + 4.0f, pp.x);
                        float dTip = pp.x - headPx;
                        tipBoost = 0.28f * exp(-(dTip * dTip) / (2.0f * 20.0f * 20.0f));
                    }
                }
                if (traceVis > 0.001f) {
                    float topSheen = 0.86f + 0.14f * clamp(0.5f - ly / (2.0f * ss.halfH), 0.0f, 1.0f);
                    float ba = borderMask * ss.borderOpacity * traceVis * 0.94f;
                    fg.xyz += clamp(float3(u.borderR, u.borderG, u.borderB) * topSheen + float3(tipBoost), 0.0f, 1.0f) * ba;
                    fg.w = clamp(fg.w + ba, 0.0f, 1.0f);
                }
            }
            float invFg = 1.0f - fg.w;
            cur = float4(fg.xyz + cur.xyz * invFg, clamp(fg.w + cur.w * invFg, 0.0f, 1.0f));
        }

        acc += cur;
    }

    float4 finalCol = acc / (float)nSamp;
    dst[dstIdx + 0] = finalCol.x;
    dst[dstIdx + 1] = finalCol.y;
    dst[dstIdx + 2] = finalCol.z;
    dst[dstIdx + 3] = finalCol.w;
}
)";

struct ShowcaseMetalState {
    std::mutex mutex;
    id<MTLDevice> device = nil;
    id<MTLComputePipelineState> downPSO = nil;
    id<MTLComputePipelineState> blurHPSO = nil;
    id<MTLComputePipelineState> blurVPSO = nil;
    id<MTLComputePipelineState> compPSO = nil;

    id<MTLBuffer> blurA = nil;
    id<MTLBuffer> blurB = nil;
    size_t blurCap = 0;

    bool ensureInit(id<MTLDevice> dev) {
        if (device == dev && downPSO && blurHPSO && blurVPSO && compPSO) return true;
        device = dev;
        NSError* err = nil;
        NSString* src = [NSString stringWithUTF8String:kShowcaseMetalShaderSrc];
        id<MTLLibrary> lib = [device newLibraryWithSource:src options:nil error:&err];
        if (!lib) return false;

        downPSO  = [device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"DownsampleBlurSrcKernel"] error:&err];
        blurHPSO = [device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"BlurHorizKernel"] error:&err];
        blurVPSO = [device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"BlurVertKernel"] error:&err];
        compPSO  = [device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ShowcaseCompositeKernel"] error:&err];
        return downPSO && blurHPSO && blurVPSO && compPSO;
    }

    bool ensureBlurBuffers(size_t bytes) {
        size_t req = std::max<size_t>(256, bytes);
        if (!blurA || !blurB || blurCap < req) {
            blurA = [device newBufferWithLength:req options:MTLResourceStorageModePrivate];
            blurB = [device newBufferWithLength:req options:MTLResourceStorageModePrivate];
            blurCap = req;
        }
        return blurA != nil && blurB != nil;
    }
};

ShowcaseMetalState& getState() {
    static ShowcaseMetalState s;
    return s;
}

} // namespace

bool runMetalShowcase(
    void* mtlCommandQueue,
    const MetalBufferDesc& dst,
    const MetalBufferDesc& src,
    const ShowcaseParams& params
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

        ShowcaseMetalState& st = getState();
        std::lock_guard<std::mutex> lock(st.mutex);
        if (!st.ensureInit(dev)) return false;

        ShowcaseUniforms u = buildShowcaseUniforms(dst.width, dst.height, src.rowFloats, dst.rowFloats, params);
        const size_t blurBytes = static_cast<size_t>(u.blurW) * u.blurH * 4 * sizeof(float);
        if (!st.ensureBlurBuffers(blurBytes)) return false;

        id<MTLCommandBuffer> cb = [queue commandBuffer];
        id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];

        if (u.bgStyle == 0 && u.bgOpacity > 0.001f) {
            MTLSize tg = MTLSizeMake(16, 16, 1);
            MTLSize blurGrid = MTLSizeMake((u.blurW + 15) / 16, (u.blurH + 15) / 16, 1);
            int dims[2] = {u.blurW, u.blurH};

            [enc setComputePipelineState:st.downPSO];
            [enc setBuffer:srcBuf offset:0 atIndex:0];
            [enc setBuffer:st.blurA offset:0 atIndex:1];
            [enc setBytes:&u length:sizeof(u) atIndex:2];
            [enc dispatchThreadgroups:blurGrid threadsPerThreadgroup:tg];

            for (int pass = 0; pass < 2; ++pass) {
                [enc setComputePipelineState:st.blurHPSO];
                [enc setBuffer:st.blurA offset:0 atIndex:0];
                [enc setBuffer:st.blurB offset:0 atIndex:1];
                [enc setBytes:dims length:sizeof(dims) atIndex:2];
                [enc dispatchThreadgroups:blurGrid threadsPerThreadgroup:tg];

                [enc setComputePipelineState:st.blurVPSO];
                [enc setBuffer:st.blurB offset:0 atIndex:0];
                [enc setBuffer:st.blurA offset:0 atIndex:1];
                [enc setBytes:dims length:sizeof(dims) atIndex:2];
                [enc dispatchThreadgroups:blurGrid threadsPerThreadgroup:tg];
            }
        }

        [enc setComputePipelineState:st.compPSO];
        [enc setBuffer:dstBuf offset:0 atIndex:0];
        [enc setBuffer:srcBuf offset:0 atIndex:1];
        [enc setBuffer:st.blurA offset:0 atIndex:2];
        [enc setBytes:&u length:sizeof(u) atIndex:3];
        MTLSize tg = MTLSizeMake(16, 16, 1);
        MTLSize grid = MTLSizeMake((dst.width + 15) / 16, (dst.height + 15) / 16, 1);
        [enc dispatchThreadgroups:grid threadsPerThreadgroup:tg];

        [enc endEncoding];
        [cb commit];
        [cb waitUntilCompleted];
        return true;
    }
}

} // namespace simple_showcase
