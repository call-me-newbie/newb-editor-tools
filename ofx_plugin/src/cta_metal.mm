#import "cta_metal.hpp"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <algorithm>
#include <cstring>
#include <mutex>

namespace simple_cta {

namespace {

static const char* kCtaMetalShaderSrc = R"(
#include <metal_stdlib>
using namespace metal;

struct CtaSubSampleGPU {
    float cx;
    float cy;
    float halfW;
    float halfH;
    float cornerRadius;
    float cardOpacity;
    float borderTrace;
    float borderOpacity;
};

struct CtaUniformsGPU {
    int width;
    int height;
    int dstRowFloats;
    int texW;

    int texH;
    float texPadPx;
    float borderPx;
    float borderR;

    float borderG;
    float borderB;
    float shadowStrength;
    float shadowOffsetY;

    float shadowTightSigma;
    float shadowWideSigma;
    int mbSamples;
    int padA;

    CtaSubSampleGPU samples[7];
};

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

inline float2 pointOnRoundedBoxPerim(float sPx, float halfW, float halfH, float r) {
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
    float s = clamp(sPx, 0.0f, tot);

    if (s <= s1) return float2(-iw + s, -halfH);
    if (s <= s2 && r > 1e-4f) { float a = -kHalfPi + (s - s1) / r; return float2(iw + r * cos(a), -ih + r * sin(a)); }
    if (s <= s3) return float2(halfW, -ih + (s - s2));
    if (s <= s4 && r > 1e-4f) { float a = (s - s3) / r; return float2(iw + r * cos(a), ih + r * sin(a)); }
    if (s <= s5) return float2(iw - (s - s4), halfH);
    if (s <= s6 && r > 1e-4f) { float a = kHalfPi + (s - s5) / r; return float2(-iw + r * cos(a), ih + r * sin(a)); }
    if (s <= s7) return float2(-halfW, ih - (s - s6));
    if (r > 1e-4f) { float a = kPi + (s - s7) / r; return float2(-iw + r * cos(a), -ih + r * sin(a)); }
    return float2(-iw, -halfH);
}

inline float4 sampleCardBilinear(const device float4* tex, int W, int H, float sx, float sy) {
    if (sx < -0.5f || sy < -0.5f || sx > (float)W - 0.5f || sy > (float)H - 0.5f) {
        return float4(0.0f);
    }
    sx = clamp(sx, 0.0f, (float)(W - 1));
    sy = clamp(sy, 0.0f, (float)(H - 1));
    int x0 = (int)floor(sx);
    int y0 = (int)floor(sy);
    int x1 = min(x0 + 1, W - 1);
    int y1 = min(y0 + 1, H - 1);
    float fx = sx - (float)x0;
    float fy = sy - (float)y0;
    float4 c00 = tex[y0 * W + x0];
    float4 c10 = tex[y0 * W + x1];
    float4 c01 = tex[y1 * W + x0];
    float4 c11 = tex[y1 * W + x1];
    return mix(mix(c00, c10, fx), mix(c01, c11, fx), fy);
}

kernel void CtaGenerateKernel(
    device float* dst                [[buffer(0)]],
    const device float4* cardTex     [[buffer(1)]],
    constant CtaUniformsGPU& u       [[buffer(2)]],
    uint2 gid                        [[thread_position_in_grid]])
{
    int x = (int)gid.x;
    int y = (int)gid.y;
    if (x >= u.width || y >= u.height) return;

    int ty = u.height - 1 - y;
    int dstIdx = y * u.dstRowFloats + x * 4;

    float cardBaseW = (float)u.texW - 2.0f * u.texPadPx;
    float cardBaseH = (float)u.texH - 2.0f * u.texPadPx;

    float4 acc = float4(0.0f);
    int nSamp = max(1, u.mbSamples);
    for (int sIdx = 0; sIdx < nSamp; ++sIdx) {
        CtaSubSampleGPU ss = u.samples[sIdx];
        if (ss.cardOpacity <= 0.001f && ss.borderOpacity <= 0.001f) continue;

        float lx = (float)x + 0.5f - ss.cx;
        float ly = (float)ty + 0.5f - ss.cy;
        float aaW = 0.85f;

        float sdf = roundedBoxSDF(float2(lx, ly), float2(ss.halfW, ss.halfH), ss.cornerRadius);
        float cardMask = 1.0f - smoothstep(-aaW, aaW, sdf);
        float borderOuter = (u.borderPx > 0.05f)
            ? (1.0f - smoothstep(u.borderPx - aaW, u.borderPx + aaW, sdf))
            : cardMask;
        float borderMask = clamp(borderOuter - cardMask, 0.0f, 1.0f);

        float drawnBorderMask = borderMask;
        float tipBoost = 0.0f;
        if (u.borderPx > 0.05f && ss.borderOpacity > 0.001f && ss.borderTrace < 0.999f) {
            if (ss.borderTrace <= 0.001f) {
                drawnBorderMask = 0.0f;
            } else {
                float halfB = u.borderPx * 0.5f;
                float cHW = ss.halfW + halfB;
                float cHH = ss.halfH + halfB;
                float cR = ss.cornerRadius + halfB;
                float2 pt = roundedBoxPerimPos(lx, ly, cHW, cHH, cR);
                float headPx = ss.borderTrace * pt.y;

                float distCurve = 1e6f;
                if (pt.x <= headPx) distCurve = fabs(roundedBoxSDF(float2(lx, ly), float2(cHW, cHH), cR));
                float2 pStart = pointOnRoundedBoxPerim(0.0f, cHW, cHH, cR);
                float2 pEnd = pointOnRoundedBoxPerim(headPx, cHW, cHH, cR);
                float distEnd = min(length(float2(lx, ly) - pStart), length(float2(lx, ly) - pEnd));
                distCurve = min(distCurve, distEnd);

                drawnBorderMask = 1.0f - smoothstep(halfB - aaW, halfB + aaW, distCurve);
                float tipDist = length(float2(lx, ly) - pEnd);
                float tipSig = max(2.0f, u.borderPx * 3.0f);
                tipBoost = exp(-(tipDist * tipDist) / (tipSig * tipSig)) *
                           (1.0f - smoothstep(0.92f, 1.0f, ss.borderTrace));
            }
        }

        float shadowAlpha = 0.0f;
        if (u.shadowStrength > 0.001f) {
            float sLx = lx;
            float sLy = ly - u.shadowOffsetY;
            if (ss.cardOpacity > 0.001f) {
                float sSdf = roundedBoxSDF(float2(sLx, sLy), float2(ss.halfW + u.borderPx, ss.halfH + u.borderPx), ss.cornerRadius + u.borderPx);
                float dOut = max(0.0f, sSdf);
                float sTight = exp(-(dOut * dOut) / (2.0f * u.shadowTightSigma * u.shadowTightSigma));
                float sWide = exp(-(dOut * dOut) / (2.0f * u.shadowWideSigma * u.shadowWideSigma));
                shadowAlpha = max(shadowAlpha, u.shadowStrength * (0.42f * sTight + 0.18f * sWide) * ss.cardOpacity);
            }
            if (u.borderPx > 0.05f && ss.borderOpacity > 0.001f && ss.borderTrace > 0.001f && ss.cardOpacity < 0.999f) {
                float halfB = u.borderPx * 0.5f;
                float cHW = ss.halfW + halfB;
                float cHH = ss.halfH + halfB;
                float cR = ss.cornerRadius + halfB;
                float distCurve = fabs(roundedBoxSDF(float2(sLx, sLy), float2(cHW, cHH), cR));
                if (ss.borderTrace < 0.999f) {
                    float2 sPt = roundedBoxPerimPos(sLx, sLy, cHW, cHH, cR);
                    float headPx = ss.borderTrace * sPt.y;
                    float2 pStart = pointOnRoundedBoxPerim(0.0f, cHW, cHH, cR);
                    float2 pEnd = pointOnRoundedBoxPerim(headPx, cHW, cHH, cR);
                    float distEnd = min(length(float2(sLx, sLy) - pStart), length(float2(sLx, sLy) - pEnd));
                    distCurve = (sPt.x <= headPx) ? min(distCurve, distEnd) : distEnd;
                }
                float dStroke = max(0.0f, distCurve - halfB);
                float stTight = exp(-(dStroke * dStroke) / (2.0f * u.shadowTightSigma * u.shadowTightSigma));
                float stWide = exp(-(dStroke * dStroke) / (2.0f * u.shadowWideSigma * u.shadowWideSigma));
                shadowAlpha = max(shadowAlpha, u.shadowStrength * (0.42f * stTight + 0.18f * stWide) * ss.borderOpacity);
            }
        }

        float4 cardSample = float4(0.0f);
        if (ss.cardOpacity > 0.001f) {
            float sx = u.texPadPx + ((lx / max(1.0f, 2.0f * ss.halfW)) + 0.5f) * cardBaseW;
            float sy = u.texPadPx + ((ly / max(1.0f, 2.0f * ss.halfH)) + 0.5f) * cardBaseH;
            cardSample = sampleCardBilinear(cardTex, u.texW, u.texH, sx, sy) * ss.cardOpacity;
        }

        float4 cur = float4(0.0f, 0.0f, 0.0f, shadowAlpha);
        float baseA = (u.borderPx > 0.05f)
            ? ((ss.borderTrace >= 0.999f)
                ? max(drawnBorderMask * ss.borderOpacity, borderOuter * ss.cardOpacity)
                : (drawnBorderMask * ss.borderOpacity))
            : 0.0f;
        if (baseA > 0.0005f) {
            float3 bCol = min(float3(1.0f), float3(u.borderR, u.borderG, u.borderB) + float3(tipBoost * 0.45f));
            float invB = 1.0f - baseA;
            cur = float4(bCol * baseA + cur.xyz * invB, baseA + cur.w * invB);
        }
        if (cardSample.w > 0.0005f) {
            float invC = 1.0f - cardSample.w;
            cur = float4(cardSample.xyz + cur.xyz * invC, cardSample.w + cur.w * invC);
        }
        acc += cur;
    }

    float4 outPx = acc / (float)nSamp;
    dst[dstIdx + 0] = outPx.x;
    dst[dstIdx + 1] = outPx.y;
    dst[dstIdx + 2] = outPx.z;
    dst[dstIdx + 3] = outPx.w;
}
)";

struct MetalCtaState {
    std::mutex mutex;
    id<MTLDevice> device = nil;
    id<MTLComputePipelineState> genPipe = nil;
    id<MTLBuffer> cardBuf = nil;
    size_t cardBufBytes = 0;
};

MetalCtaState& getState() {
    static MetalCtaState s;
    return s;
}

bool ensurePipelineLocked(MetalCtaState& s, id<MTLDevice> device) {
    if (s.device == device && s.genPipe) return true;
    NSError* err = nil;
    NSString* srcStr = [NSString stringWithUTF8String:kCtaMetalShaderSrc];
    id<MTLLibrary> lib = [device newLibraryWithSource:srcStr options:nil error:&err];
    if (!lib) return false;
    id<MTLFunction> fn = [lib newFunctionWithName:@"CtaGenerateKernel"];
    if (!fn) return false;
    id<MTLComputePipelineState> pipe = [device newComputePipelineStateWithFunction:fn error:&err];
    if (!pipe) return false;
    s.device = device;
    s.genPipe = pipe;
    s.cardBuf = nil;
    s.cardBufBytes = 0;
    return true;
}

} // namespace

bool runMetalCta(
    void* metalCommandQueue,
    const MetalBufferDesc& dst,
    const CtaParams& params,
    CtaCache* cache
) {
    if (!metalCommandQueue || !dst.mtlBuffer || dst.width <= 0 || dst.height <= 0) {
        return false;
    }

    @autoreleasepool {
        id<MTLCommandQueue> queue = (__bridge id<MTLCommandQueue>)metalCommandQueue;
        id<MTLDevice> device = [queue device];
        if (!device) return false;

        id<MTLBuffer> dstBuf = (__bridge id<MTLBuffer>)dst.mtlBuffer;

        CtaUniforms u = buildCtaUniforms(dst.width, dst.height, dst.rowFloats, params);
        cv::Mat cardTex = renderCtaCardTexture(u, params, cache);
        if (cardTex.empty() || !cardTex.isContinuous()) cardTex = cardTex.clone();
        const size_t texBytes = static_cast<size_t>(u.texW) * static_cast<size_t>(u.texH) * 4u * sizeof(float);

        MetalCtaState& st = getState();
        std::lock_guard<std::mutex> lock(st.mutex);
        if (!ensurePipelineLocked(st, device)) return false;

        if (!st.cardBuf || st.cardBufBytes < texBytes) {
            st.cardBuf = [device newBufferWithLength:texBytes options:MTLResourceStorageModeShared];
            if (!st.cardBuf) return false;
            st.cardBufBytes = texBytes;
        }
        std::memcpy([st.cardBuf contents], cardTex.data, texBytes);

        id<MTLCommandBuffer> cmdBuf = [queue commandBuffer];
        if (!cmdBuf) return false;
        id<MTLComputeCommandEncoder> enc = [cmdBuf computeCommandEncoder];
        if (!enc) return false;

        [enc setComputePipelineState:st.genPipe];
        [enc setBuffer:dstBuf offset:0 atIndex:0];
        [enc setBuffer:st.cardBuf offset:0 atIndex:1];
        [enc setBytes:&u length:sizeof(CtaUniforms) atIndex:2];

        MTLSize gridSize = MTLSizeMake(static_cast<NSUInteger>(dst.width), static_cast<NSUInteger>(dst.height), 1);
        MTLSize groupSize = MTLSizeMake(16, 16, 1);
        [enc dispatchThreads:gridSize threadsPerThreadgroup:groupSize];
        [enc endEncoding];

        [cmdBuf commit];
        [cmdBuf waitUntilCompleted];
        return ([cmdBuf status] == MTLCommandBufferStatusCompleted);
    }
}

} // namespace simple_cta
