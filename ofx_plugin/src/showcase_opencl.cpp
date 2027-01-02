#include "showcase_opencl.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>

#if defined(_WIN32) || defined(_WIN64)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #define SHOWCASE_CL_CALL __stdcall
#else
  #include <dlfcn.h>
  #define SHOWCASE_CL_CALL
#endif

namespace simple_showcase {

namespace {

using cl_int = int32_t;
using cl_uint = uint32_t;
using cl_ulong = uint64_t;
using cl_bool = cl_uint;
using cl_bitfield = cl_ulong;
using cl_mem_flags = cl_bitfield;
using cl_command_queue_info = cl_uint;

struct _cl_context;
struct _cl_device_id;
struct _cl_command_queue;
struct _cl_mem;
struct _cl_program;
struct _cl_kernel;
struct _cl_event;

using cl_context = _cl_context*;
using cl_device_id = _cl_device_id*;
using cl_command_queue = _cl_command_queue*;
using cl_mem = _cl_mem*;
using cl_program = _cl_program*;
using cl_kernel = _cl_kernel*;
using cl_event = _cl_event*;

constexpr cl_int CL_SUCCESS = 0;
constexpr cl_bool CL_FALSE = 0;
constexpr cl_command_queue_info CL_QUEUE_CONTEXT = 0x1090;
constexpr cl_command_queue_info CL_QUEUE_DEVICE = 0x1091;
constexpr cl_mem_flags CL_MEM_READ_WRITE = (1ULL << 0);
constexpr cl_mem_flags CL_MEM_READ_ONLY = (1ULL << 2);

using pfn_clGetCommandQueueInfo = cl_int(SHOWCASE_CL_CALL*)(
    cl_command_queue, cl_command_queue_info, size_t, void*, size_t*);
using pfn_clCreateBuffer = cl_mem(SHOWCASE_CL_CALL*)(
    cl_context, cl_mem_flags, size_t, void*, cl_int*);
using pfn_clReleaseMemObject = cl_int(SHOWCASE_CL_CALL*)(cl_mem);
using pfn_clCreateProgramWithSource = cl_program(SHOWCASE_CL_CALL*)(
    cl_context, cl_uint, const char**, const size_t*, cl_int*);
using pfn_clBuildProgram = cl_int(SHOWCASE_CL_CALL*)(
    cl_program, cl_uint, const cl_device_id*, const char*,
    void(SHOWCASE_CL_CALL*)(cl_program, void*), void*);
using pfn_clReleaseProgram = cl_int(SHOWCASE_CL_CALL*)(cl_program);
using pfn_clCreateKernel = cl_kernel(SHOWCASE_CL_CALL*)(
    cl_program, const char*, cl_int*);
using pfn_clSetKernelArg = cl_int(SHOWCASE_CL_CALL*)(
    cl_kernel, cl_uint, size_t, const void*);
using pfn_clEnqueueNDRangeKernel = cl_int(SHOWCASE_CL_CALL*)(
    cl_command_queue, cl_kernel, cl_uint, const size_t*, const size_t*,
    const size_t*, cl_uint, const cl_event*, cl_event*);
using pfn_clEnqueueWriteBuffer = cl_int(SHOWCASE_CL_CALL*)(
    cl_command_queue, cl_mem, cl_bool, size_t, size_t, const void*,
    cl_uint, const cl_event*, cl_event*);

struct OpenCLApi {
    bool attempted = false;
    bool loaded = false;
    pfn_clGetCommandQueueInfo getCommandQueueInfo = nullptr;
    pfn_clCreateBuffer createBuffer = nullptr;
    pfn_clReleaseMemObject releaseMemObject = nullptr;
    pfn_clCreateProgramWithSource createProgramWithSource = nullptr;
    pfn_clBuildProgram buildProgram = nullptr;
    pfn_clReleaseProgram releaseProgram = nullptr;
    pfn_clCreateKernel createKernel = nullptr;
    pfn_clSetKernelArg setKernelArg = nullptr;
    pfn_clEnqueueNDRangeKernel enqueueNDRangeKernel = nullptr;
    pfn_clEnqueueWriteBuffer enqueueWriteBuffer = nullptr;
};

std::mutex gClApiMutex;
OpenCLApi gClApi;

const OpenCLApi* loadOpenCLApi() {
    std::lock_guard<std::mutex> lock(gClApiMutex);
    if (gClApi.attempted) return gClApi.loaded ? &gClApi : nullptr;
    gClApi.attempted = true;

#if defined(_WIN32) || defined(_WIN64)
    HMODULE lib = LoadLibraryA("OpenCL.dll");
    if (!lib) return nullptr;
    auto loadSym = [&](const char* name) -> void* {
        return reinterpret_cast<void*>(GetProcAddress(lib, name));
    };
#else
    void* lib = dlopen("libOpenCL.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!lib) lib = dlopen("libOpenCL.so", RTLD_LAZY | RTLD_LOCAL);
    if (!lib) return nullptr;
    auto loadSym = [&](const char* name) -> void* {
        return dlsym(lib, name);
    };
#endif

    gClApi.getCommandQueueInfo = reinterpret_cast<pfn_clGetCommandQueueInfo>(loadSym("clGetCommandQueueInfo"));
    gClApi.createBuffer = reinterpret_cast<pfn_clCreateBuffer>(loadSym("clCreateBuffer"));
    gClApi.releaseMemObject = reinterpret_cast<pfn_clReleaseMemObject>(loadSym("clReleaseMemObject"));
    gClApi.createProgramWithSource = reinterpret_cast<pfn_clCreateProgramWithSource>(loadSym("clCreateProgramWithSource"));
    gClApi.buildProgram = reinterpret_cast<pfn_clBuildProgram>(loadSym("clBuildProgram"));
    gClApi.releaseProgram = reinterpret_cast<pfn_clReleaseProgram>(loadSym("clReleaseProgram"));
    gClApi.createKernel = reinterpret_cast<pfn_clCreateKernel>(loadSym("clCreateKernel"));
    gClApi.setKernelArg = reinterpret_cast<pfn_clSetKernelArg>(loadSym("clSetKernelArg"));
    gClApi.enqueueNDRangeKernel = reinterpret_cast<pfn_clEnqueueNDRangeKernel>(loadSym("clEnqueueNDRangeKernel"));
    gClApi.enqueueWriteBuffer = reinterpret_cast<pfn_clEnqueueWriteBuffer>(loadSym("clEnqueueWriteBuffer"));

    gClApi.loaded =
        gClApi.getCommandQueueInfo && gClApi.createBuffer && gClApi.releaseMemObject &&
        gClApi.createProgramWithSource && gClApi.buildProgram && gClApi.releaseProgram &&
        gClApi.createKernel && gClApi.setKernelArg && gClApi.enqueueNDRangeKernel &&
        gClApi.enqueueWriteBuffer;
    return gClApi.loaded ? &gClApi : nullptr;
}

static const char* kShowcaseOpenCLSrc = R"(
inline float4 fetchSrcTopDown(__global const float* src, int W, int H, int rowFloats, int tx, int ty) {
    int cx = clamp(tx, 0, W - 1);
    int cy = clamp(ty, 0, H - 1);
    int fy = H - 1 - cy;
    int idx = fy * rowFloats + cx * 4;
    return (float4)(src[idx + 0], src[idx + 1], src[idx + 2], src[idx + 3]);
}

inline float4 sampleSrcBilinear(__global const float* src, int W, int H, int rowFloats, float sx, float sy) {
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

inline float4 sampleBlurBilinear(__global const float4* buf, int W, int H, float sx, float sy) {
    sx = clamp(sx, 0.0f, (float)(W - 1));
    sy = clamp(sy, 0.0f, (float)(H - 1));
    int x0 = (int)floor(sx);
    int y0 = (int)floor(sy);
    int x1 = min(x0 + 1, W - 1);
    int y1 = min(y0 + 1, H - 1);
    float fx = sx - (float)x0;
    float fy = sy - (float)y0;
    return mix(mix(buf[y0 * W + x0], buf[y0 * W + x1], fx), mix(buf[y1 * W + x0], buf[y1 * W + x1], fx), fy);
}

inline float roundedBoxSDF(float2 p, float2 halfExt, float r) {
    float2 q = fabs(p) - (halfExt - (float2)(r, r));
    return length(fmax(q, (float2)(0.0f, 0.0f))) + fmin(fmax(q.x, q.y), 0.0f) - r;
}

inline float2 roundedBoxPerimPos(float lx, float ly, float halfW, float halfH, float r) {
    float kHalfPi = 1.57079633f;
    float kPi = 3.14159265f;
    float iw = fmax(0.0f, halfW - r);
    float ih = fmax(0.0f, halfH - r);
    float arc = kHalfPi * r;
    float s1 = 2.0f * iw;
    float s2 = s1 + arc;
    float s3 = s2 + 2.0f * ih;
    float s4 = s3 + arc;
    float s5 = s4 + 2.0f * iw;
    float s6 = s5 + arc;
    float s7 = s6 + 2.0f * ih;
    float tot = fmax(1.0f, s7 + arc);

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
    return (float2)(pos, tot);
}

inline float2 pointOnRoundedBoxPerim(float sPx, float halfW, float halfH, float r) {
    float kHalfPi = 1.57079633f;
    float kPi = 3.14159265f;
    float iw = fmax(0.0f, halfW - r);
    float ih = fmax(0.0f, halfH - r);
    float arc = kHalfPi * r;
    float s1 = 2.0f * iw;
    float s2 = s1 + arc;
    float s3 = s2 + 2.0f * ih;
    float s4 = s3 + arc;
    float s5 = s4 + 2.0f * iw;
    float s6 = s5 + arc;
    float s7 = s6 + 2.0f * ih;
    float tot = fmax(1.0f, s7 + arc);
    float s = clamp(sPx, 0.0f, tot);

    if (s <= s1) return (float2)(-iw + s, -halfH);
    if (s <= s2 && r > 1e-4f) { float a = -kHalfPi + (s - s1) / r; return (float2)(iw + r * cos(a), -ih + r * sin(a)); }
    if (s <= s3) return (float2)(halfW, -ih + (s - s2));
    if (s <= s4 && r > 1e-4f) { float a = (s - s3) / r; return (float2)(iw + r * cos(a), ih + r * sin(a)); }
    if (s <= s5) return (float2)(iw - (s - s4), halfH);
    if (s <= s6 && r > 1e-4f) { float a = kHalfPi + (s - s5) / r; return (float2)(-iw + r * cos(a), ih + r * sin(a)); }
    if (s <= s7) return (float2)(-halfW, ih - (s - s6));
    if (r > 1e-4f) { float a = kPi + (s - s7) / r; return (float2)(-iw + r * cos(a), -ih + r * sin(a)); }
    return (float2)(-iw, -halfH);
}

__kernel void DownsampleBlurSrcKernel(
    __global const float* src,
    __global float4* dstBlur,
    int width, int height, int srcRowFloats,
    float srcX1, float srcY1, float srcW, float srcH,
    int blurW, int blurH)
{
    int bx = (int)get_global_id(0);
    int by = (int)get_global_id(1);
    if (bx >= blurW || by >= blurH) return;
    float cellW = srcW / (float)blurW;
    float cellH = srcH / (float)blurH;
    float baseX = srcX1 + (float)bx * cellW;
    float baseY = srcY1 + (float)by * cellH;
    float4 acc = (float4)(0.0f);
    for (int sy = 0; sy < 4; ++sy) {
        float py = baseY + ((float)sy + 0.5f) * (cellH * 0.25f);
        for (int sx = 0; sx < 4; ++sx) {
            float px = baseX + ((float)sx + 0.5f) * (cellW * 0.25f);
            acc += sampleSrcBilinear(src, width, height, srcRowFloats, px, py);
        }
    }
    dstBlur[by * blurW + bx] = acc * (1.0f / 16.0f);
}

__kernel void BlurHorizKernel(__global const float4* src, __global float4* dst, int W, int H) {
    int x = (int)get_global_id(0);
    int y = (int)get_global_id(1);
    if (x >= W || y >= H) return;
    float4 sum = (float4)(0.0f);
    float wSum = 0.0f;
    float inv2Sig2 = 1.0f / (2.0f * 5.8f * 5.8f);
    for (int dx = -10; dx <= 10; ++dx) {
        int sx = clamp(x + dx, 0, W - 1);
        float w = exp(-(float)(dx * dx) * inv2Sig2);
        sum += src[y * W + sx] * w;
        wSum += w;
    }
    dst[y * W + x] = sum / wSum;
}

__kernel void BlurVertKernel(__global const float4* src, __global float4* dst, int W, int H) {
    int x = (int)get_global_id(0);
    int y = (int)get_global_id(1);
    if (x >= W || y >= H) return;
    float4 sum = (float4)(0.0f);
    float wSum = 0.0f;
    float inv2Sig2 = 1.0f / (2.0f * 5.8f * 5.8f);
    for (int dy = -10; dy <= 10; ++dy) {
        int sy = clamp(y + dy, 0, H - 1);
        float w = exp(-(float)(dy * dy) * inv2Sig2);
        sum += src[sy * W + x] * w;
        wSum += w;
    }
    dst[y * W + x] = sum / wSum;
}

__kernel void ShowcaseCompositeKernel(
    __global float* dst,
    __global const float* src,
    __global const float4* blurBg,
    __global const float* sampleBuf, // 8 floats per subsample: cx, cy, halfW, halfH, cornerRadius, cardOpacity, 0, 0
    int width, int height, int srcRowFloats, int dstRowFloats,
    float4 srcRect,
    float4 borderStyle,  // borderPx, shadowStrength, shadowOffsetY, bgOpacity
    float4 borderCol,    // r, g, b, focal
    float4 tiltShadow,   // sinTilt, cosTilt, shadowTightSigma, shadowWideSigma
    float bgDim, int bgStyle, int blurW, int blurH, int mbSamples)
{
    int x = (int)get_global_id(0);
    int y = (int)get_global_id(1);
    if (x >= width || y >= height) return;

    int ty = height - 1 - y;
    int dstIdx = y * dstRowFloats + x * 4;
    float bgOpacity = borderStyle.w;

    if (mbSamples == 1 && sampleBuf[5] <= 0.001f && sampleBuf[7] <= 0.001f && bgOpacity <= 0.001f) {
        dst[dstIdx + 0] = 0.0f; dst[dstIdx + 1] = 0.0f; dst[dstIdx + 2] = 0.0f; dst[dstIdx + 3] = 0.0f;
        return;
    }

    float nx = ((float)x + 0.5f) / (float)width;
    float ny = ((float)ty + 0.5f) / (float)height;

    float4 bg = (float4)(0.0f);
    if (bgStyle == 0) {
        float4 bc = sampleBlurBilinear(blurBg, blurW, blurH, nx * (float)(blurW - 1), ny * (float)(blurH - 1));
        float bAlpha = fmax(0.001f, bc.w);
        float3 col = clamp(bc.xyz / bAlpha, 0.0f, 1.0f);
        float lum = dot(col, (float3)(0.299f, 0.587f, 0.114f));
        col = clamp((float3)(lum) + (col - (float3)(lum)) * 1.22f, 0.0f, 1.0f);
        float2 v = ((float2)(nx, ny) - (float2)(0.5f, 0.5f)) * 2.0f;
        float vig = 1.0f - 0.24f * clamp(0.55f * dot(v, v), 0.0f, 1.0f);
        float dimMul = (1.0f - 0.80f * bgDim) * vig;
        bg = (float4)(col * dimMul * bgOpacity, bgOpacity);
    } else if (bgStyle == 1) {
        float2 v = ((float2)(nx, ny) - (float2)(0.5f, 0.5f)) * 2.0f;
        float t = clamp(length(v) * 0.72f, 0.0f, 1.0f);
        float baseBright = 1.0f - 0.55f * bgDim;
        float3 col = mix((float3)(0.115f, 0.135f, 0.185f), (float3)(0.042f, 0.052f, 0.078f), t) * baseBright;
        bg = (float4)(col * bgOpacity, bgOpacity);
    } else if (bgStyle == 2) {
        float2 v = ((float2)(nx, ny) - (float2)(0.35f, 0.30f)) * 1.8f;
        float t = clamp(length(v) * 0.78f, 0.0f, 1.0f);
        float baseBright = 1.0f - 0.50f * bgDim;
        float3 col = mix((float3)(0.240f, 0.160f, 0.110f), (float3)(0.055f, 0.058f, 0.088f), t) * baseBright;
        bg = (float4)(col * bgOpacity, bgOpacity);
    } else {
        bg = (float4)(0.0f, 0.0f, 0.0f, bgDim * bgOpacity);
    }

    float4 acc = (float4)(0.0f);
    int nSamp = max(1, mbSamples);
    float borderPx = borderStyle.x;
    float shadowStr = borderStyle.y;
    float shadowOffY = borderStyle.z;
    float sinTilt = tiltShadow.x;
    float cosTilt = tiltShadow.y;
    float focal = borderCol.w;

    for (int sIdx = 0; sIdx < nSamp; ++sIdx) {
        int bo = sIdx * 8;
        float cx = sampleBuf[bo + 0];
        float cy = sampleBuf[bo + 1];
        float halfW = sampleBuf[bo + 2];
        float halfH = sampleBuf[bo + 3];
        float cornerR = sampleBuf[bo + 4];
        float cardOp = sampleBuf[bo + 5];
        float bTrace = sampleBuf[bo + 6];
        float bOp = sampleBuf[bo + 7];

        float dx = (float)x + 0.5f - cx;
        float dy = (float)ty + 0.5f - cy;
        float denom = dx * sinTilt + focal * cosTilt;
        if (denom <= 1.0f || (cardOp <= 0.001f && bOp <= 0.001f)) {
            acc += bg;
            continue;
        }

        float invDenom = focal / denom;
        float lx = dx * invDenom;
        float ly = dy * (invDenom * cosTilt);
        float aaW = clamp(0.85f * invDenom, 0.65f, 1.8f);

        float2 halfExt = (float2)(halfW, halfH);
        float sdf = roundedBoxSDF((float2)(lx, ly), halfExt, cornerR);
        float cardMask = 1.0f - smoothstep(-aaW, aaW, sdf);
        float borderOuter = (borderPx > 0.05f)
            ? (1.0f - smoothstep(borderPx - aaW, borderPx + aaW, sdf))
            : cardMask;
        float borderMask = clamp(borderOuter - cardMask, 0.0f, 1.0f);

        float drawnBorderMask = borderMask;
        float tipBoost = 0.0f;
        if (borderPx > 0.05f && bOp > 0.001f && bTrace < 0.999f) {
            if (bTrace <= 0.001f) {
                drawnBorderMask = 0.0f;
            } else {
                float halfB = borderPx * 0.5f;
                float cHW = halfW + halfB;
                float cHH = halfH + halfB;
                float cR  = cornerR + halfB;
                float dCenter = roundedBoxSDF((float2)(lx, ly), (float2)(cHW, cHH), cR);
                float2 pp = roundedBoxPerimPos(lx, ly, cHW, cHH, cR);
                float headPx = bTrace * pp.y;
                float dStroke = fabs(dCenter);
                if (pp.x > headPx) {
                    float2 startPt = (float2)(-fmax(0.0f, cHW - cR), -cHH);
                    float2 headPt = pointOnRoundedBoxPerim(headPx, cHW, cHH, cR);
                    float2 p2 = (float2)(lx, ly);
                    dStroke = fmin(length(p2 - startPt), length(p2 - headPt));
                }
                drawnBorderMask = 1.0f - smoothstep(halfB - aaW, halfB + aaW, dStroke);
                float dTip = pp.x - headPx;
                tipBoost = 0.28f * exp(-(dTip * dTip) / (2.0f * 20.0f * 20.0f));
            }
        } else if (borderPx <= 0.05f) {
            drawnBorderMask = 0.0f;
        }

        float shA = 0.0f;
        if (shadowStr > 0.001f && (cardOp > 0.001f || (borderPx > 0.05f && bOp > 0.001f && bTrace > 0.001f))) {
            float cardShA = 0.0f;
            if (cardOp > 0.001f && borderOuter < 0.999f) {
                float dSh = roundedBoxSDF((float2)(lx, ly - shadowOffY), halfExt, cornerR);
                float posD = fmax(0.0f, dSh - borderPx);
                float sTight = exp(-(posD * posD) / (2.0f * tiltShadow.z * tiltShadow.z));
                float sWide  = exp(-(posD * posD) / (2.0f * tiltShadow.w * tiltShadow.w));
                cardShA = shadowStr * (0.42f * sTight + 0.18f * sWide) * (1.0f - borderOuter);
            }
            float stShA = 0.0f;
            if (cardOp < 0.999f && borderPx > 0.05f && bOp > 0.001f && bTrace > 0.001f) {
                float halfB = borderPx * 0.5f;
                float cHW = halfW + halfB;
                float cHH = halfH + halfB;
                float cR  = cornerR + halfB;
                float qy = ly - shadowOffY;
                float dSt = roundedBoxSDF((float2)(lx, qy), (float2)(cHW, cHH), cR);
                float ringDist = fmax(0.0f, fabs(dSt) - halfB);
                if (ringDist < tiltShadow.w * 4.0f) {
                    float dCurve = ringDist;
                    if (bTrace < 0.999f) {
                        float2 ppSh = roundedBoxPerimPos(lx, qy, cHW, cHH, cR);
                        float headPx = bTrace * ppSh.y;
                        if (ppSh.x > headPx) {
                            float2 startPt = (float2)(-fmax(0.0f, cHW - cR), -cHH);
                            float2 headPt = pointOnRoundedBoxPerim(headPx, cHW, cHH, cR);
                            float2 q = (float2)(lx, qy);
                            float endDist = fmin(length(q - startPt), length(q - headPt));
                            dCurve = fmax(0.0f, endDist - halfB);
                        }
                    }
                    float sTight = exp(-(dCurve * dCurve) / (2.0f * tiltShadow.z * tiltShadow.z));
                    float sWide  = exp(-(dCurve * dCurve) / (2.0f * tiltShadow.w * tiltShadow.w));
                    stShA = shadowStr * bOp * (0.42f * sTight + 0.18f * sWide);
                }
            }
            shA = stShA * (1.0f - cardOp) + cardShA * cardOp;
        }

        float invSh = 1.0f - shA;
        float4 cur = (float4)(bg.xyz * invSh, clamp(shA + bg.w * invSh, 0.0f, 1.0f));

        if (cardMask > 0.001f || drawnBorderMask > 0.001f) {
            float4 fg = (float4)(0.0f);
            if (cardMask > 0.001f && cardOp > 0.001f) {
                float uCoord = clamp((lx + halfW) / (2.0f * halfW), 0.0f, 1.0f);
                float vCoord = clamp((ly + halfH) / (2.0f * halfH), 0.0f, 1.0f);
                float sx = srcRect.x + uCoord * (srcRect.z - 1.0f);
                float sy = srcRect.y + vCoord * (srcRect.w - 1.0f);
                float4 px = sampleSrcBilinear(src, width, height, srcRowFloats, sx, sy);
                float pa = clamp(px.w, 0.0f, 1.0f);
                float maxRgb = fmax(px.x, fmax(px.y, px.z));
                float3 straight = (pa > 0.004f && maxRgb <= pa + 0.02f) ? clamp(px.xyz / pa, 0.0f, 1.0f) : clamp(px.xyz, 0.0f, 1.0f);
                float ca = pa * cardMask * cardOp;
                fg += (float4)(straight * ca, ca);
            }
            if (drawnBorderMask > 0.001f && bOp > 0.001f) {
                float topSheen = 0.86f + 0.14f * clamp(0.5f - ly / (2.0f * halfH), 0.0f, 1.0f);
                float ba = drawnBorderMask * bOp * 0.94f;
                float invBa = 1.0f - ba;
                fg.xyz = clamp(borderCol.xyz * topSheen + (float3)(tipBoost), 0.0f, 1.0f) * ba + fg.xyz * invBa;
                fg.w = clamp(ba + fg.w * invBa, 0.0f, 1.0f);
            }
            float invFg = 1.0f - fg.w;
            cur = (float4)(fg.xyz + cur.xyz * invFg, clamp(fg.w + cur.w * invFg, 0.0f, 1.0f));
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

struct CLState {
    cl_context ctx = nullptr;
    cl_device_id dev = nullptr;
    cl_program prog = nullptr;
    cl_kernel downK = nullptr;
    cl_kernel blurHK = nullptr;
    cl_kernel blurVK = nullptr;
    cl_kernel compK = nullptr;
    cl_mem blurA = nullptr;
    cl_mem blurB = nullptr;
    size_t blurCap = 0;
    cl_mem sampleBuf = nullptr;

    bool ensureBuffers(const OpenCLApi* api, size_t blurBytes) {
        size_t req = std::max<size_t>(256, blurBytes);
        if (!blurA || !blurB || blurCap < req) {
            if (blurA) api->releaseMemObject(blurA);
            if (blurB) api->releaseMemObject(blurB);
            cl_int e1 = CL_SUCCESS, e2 = CL_SUCCESS;
            blurA = api->createBuffer(ctx, CL_MEM_READ_WRITE, req, nullptr, &e1);
            blurB = api->createBuffer(ctx, CL_MEM_READ_WRITE, req, nullptr, &e2);
            if (!blurA || !blurB || e1 != CL_SUCCESS || e2 != CL_SUCCESS) { blurCap = 0; return false; }
            blurCap = req;
        }
        if (!sampleBuf) {
            cl_int e = CL_SUCCESS;
            sampleBuf = api->createBuffer(ctx, CL_MEM_READ_ONLY, sizeof(ShowcaseSubSample) * kMaxMotionBlurSamples, nullptr, &e);
            if (!sampleBuf || e != CL_SUCCESS) return false;
        }
        return true;
    }
};

std::mutex gClStateMutex;
std::unordered_map<cl_context, CLState> gClStates;

CLState* getOrInit(const OpenCLApi* api, cl_command_queue queue) {
    cl_context ctx = nullptr;
    cl_device_id dev = nullptr;
    if (api->getCommandQueueInfo(queue, CL_QUEUE_CONTEXT, sizeof(ctx), &ctx, nullptr) != CL_SUCCESS || !ctx) return nullptr;
    if (api->getCommandQueueInfo(queue, CL_QUEUE_DEVICE, sizeof(dev), &dev, nullptr) != CL_SUCCESS || !dev) return nullptr;
    auto& st = gClStates[ctx];
    if (st.prog && st.downK && st.blurHK && st.blurVK && st.compK) return &st;

    st.ctx = ctx; st.dev = dev;
    cl_int err = CL_SUCCESS;
    const char* srcPtr = kShowcaseOpenCLSrc;
    const size_t srcLen = std::strlen(kShowcaseOpenCLSrc);
    st.prog = api->createProgramWithSource(ctx, 1, &srcPtr, &srcLen, &err);
    if (!st.prog || err != CL_SUCCESS) { st.prog = nullptr; return nullptr; }
    if (api->buildProgram(st.prog, 1, &dev, "-cl-fast-relaxed-math", nullptr, nullptr) != CL_SUCCESS) {
        api->releaseProgram(st.prog);
        st.prog = nullptr;
        return nullptr;
    }
    st.downK  = api->createKernel(st.prog, "DownsampleBlurSrcKernel", &err);
    st.blurHK = api->createKernel(st.prog, "BlurHorizKernel", &err);
    st.blurVK = api->createKernel(st.prog, "BlurVertKernel", &err);
    st.compK  = api->createKernel(st.prog, "ShowcaseCompositeKernel", &err);
    return (st.downK && st.blurHK && st.blurVK && st.compK) ? &st : nullptr;
}

inline size_t roundUp(size_t n, size_t m) { return ((n + m - 1) / m) * m; }

} // namespace

bool isOpenCLAvailable() {
    return loadOpenCLApi() != nullptr;
}

bool runOpenCLShowcase(
    void* clCmdQueue,
    const OpenCLBufferDesc& dst,
    const OpenCLBufferDesc& src,
    const ShowcaseParams& params
) {
    if (!clCmdQueue || !dst.clMem || !src.clMem || dst.width <= 0 || dst.height <= 0) return false;
    const OpenCLApi* api = loadOpenCLApi();
    if (!api) return false;

    std::lock_guard<std::mutex> lock(gClStateMutex);
    auto queue = reinterpret_cast<cl_command_queue>(clCmdQueue);
    auto dstMem = reinterpret_cast<cl_mem>(dst.clMem);
    auto srcMem = reinterpret_cast<cl_mem>(src.clMem);
    CLState* st = getOrInit(api, queue);
    if (!st) return false;

    ShowcaseUniforms u = buildShowcaseUniforms(dst.width, dst.height, src.rowFloats, dst.rowFloats, params);
    if (!st->ensureBuffers(api, static_cast<size_t>(u.blurW) * u.blurH * 4 * sizeof(float))) return false;

    if (api->enqueueWriteBuffer(queue, st->sampleBuf, CL_FALSE, 0,
                                sizeof(ShowcaseSubSample) * kMaxMotionBlurSamples,
                                u.samples, 0, nullptr, nullptr) != CL_SUCCESS) {
        return false;
    }

    size_t local[2] = {16, 16};
    if (u.bgStyle == 0 && u.bgOpacity > 0.001f) {
        size_t bGlobal[2] = {roundUp(u.blurW, 16), roundUp(u.blurH, 16)};
        cl_int e = CL_SUCCESS;
        e |= api->setKernelArg(st->downK, 0, sizeof(cl_mem), &srcMem);
        e |= api->setKernelArg(st->downK, 1, sizeof(cl_mem), &st->blurA);
        e |= api->setKernelArg(st->downK, 2, sizeof(int), &u.width);
        e |= api->setKernelArg(st->downK, 3, sizeof(int), &u.height);
        e |= api->setKernelArg(st->downK, 4, sizeof(int), &u.srcRowFloats);
        e |= api->setKernelArg(st->downK, 5, sizeof(float), &u.srcX1);
        e |= api->setKernelArg(st->downK, 6, sizeof(float), &u.srcY1);
        e |= api->setKernelArg(st->downK, 7, sizeof(float), &u.srcW);
        e |= api->setKernelArg(st->downK, 8, sizeof(float), &u.srcH);
        e |= api->setKernelArg(st->downK, 9, sizeof(int), &u.blurW);
        e |= api->setKernelArg(st->downK, 10, sizeof(int), &u.blurH);
        if (e != CL_SUCCESS || api->enqueueNDRangeKernel(queue, st->downK, 2, nullptr, bGlobal, local, 0, nullptr, nullptr) != CL_SUCCESS) return false;

        for (int pass = 0; pass < 2; ++pass) {
            e = CL_SUCCESS;
            e |= api->setKernelArg(st->blurHK, 0, sizeof(cl_mem), &st->blurA);
            e |= api->setKernelArg(st->blurHK, 1, sizeof(cl_mem), &st->blurB);
            e |= api->setKernelArg(st->blurHK, 2, sizeof(int), &u.blurW);
            e |= api->setKernelArg(st->blurHK, 3, sizeof(int), &u.blurH);
            if (e != CL_SUCCESS || api->enqueueNDRangeKernel(queue, st->blurHK, 2, nullptr, bGlobal, local, 0, nullptr, nullptr) != CL_SUCCESS) return false;

            e = CL_SUCCESS;
            e |= api->setKernelArg(st->blurVK, 0, sizeof(cl_mem), &st->blurB);
            e |= api->setKernelArg(st->blurVK, 1, sizeof(cl_mem), &st->blurA);
            e |= api->setKernelArg(st->blurVK, 2, sizeof(int), &u.blurW);
            e |= api->setKernelArg(st->blurVK, 3, sizeof(int), &u.blurH);
            if (e != CL_SUCCESS || api->enqueueNDRangeKernel(queue, st->blurVK, 2, nullptr, bGlobal, local, 0, nullptr, nullptr) != CL_SUCCESS) return false;
        }
    }

    float srcRect[4]     = {u.srcX1, u.srcY1, u.srcW, u.srcH};
    float borderStyle[4] = {u.borderPx, u.shadowStrength, u.shadowOffsetY, u.bgOpacity};
    float borderCol[4]   = {u.borderR, u.borderG, u.borderB, u.focal};
    float tiltShadow[4]  = {u.sinTilt, u.cosTilt, u.shadowTightSigma, u.shadowWideSigma};

    cl_int e = CL_SUCCESS;
    e |= api->setKernelArg(st->compK, 0, sizeof(cl_mem), &dstMem);
    e |= api->setKernelArg(st->compK, 1, sizeof(cl_mem), &srcMem);
    e |= api->setKernelArg(st->compK, 2, sizeof(cl_mem), &st->blurA);
    e |= api->setKernelArg(st->compK, 3, sizeof(cl_mem), &st->sampleBuf);
    e |= api->setKernelArg(st->compK, 4, sizeof(int), &u.width);
    e |= api->setKernelArg(st->compK, 5, sizeof(int), &u.height);
    e |= api->setKernelArg(st->compK, 6, sizeof(int), &u.srcRowFloats);
    e |= api->setKernelArg(st->compK, 7, sizeof(int), &u.dstRowFloats);
    e |= api->setKernelArg(st->compK, 8, sizeof(srcRect), srcRect);
    e |= api->setKernelArg(st->compK, 9, sizeof(borderStyle), borderStyle);
    e |= api->setKernelArg(st->compK, 10, sizeof(borderCol), borderCol);
    e |= api->setKernelArg(st->compK, 11, sizeof(tiltShadow), tiltShadow);
    e |= api->setKernelArg(st->compK, 12, sizeof(float), &u.bgDim);
    e |= api->setKernelArg(st->compK, 13, sizeof(int), &u.bgStyle);
    e |= api->setKernelArg(st->compK, 14, sizeof(int), &u.blurW);
    e |= api->setKernelArg(st->compK, 15, sizeof(int), &u.blurH);
    e |= api->setKernelArg(st->compK, 16, sizeof(int), &u.mbSamples);
    if (e != CL_SUCCESS) return false;

    size_t global[2] = {roundUp(dst.width, 16), roundUp(dst.height, 16)};
    return api->enqueueNDRangeKernel(queue, st->compK, 2, nullptr, global, local, 0, nullptr, nullptr) == CL_SUCCESS;
}

} // namespace simple_showcase
