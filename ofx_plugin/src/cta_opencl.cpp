#include "cta_opencl.hpp"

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
  #define CTA_CL_CALL __stdcall
#else
  #include <dlfcn.h>
  #define CTA_CL_CALL
#endif

namespace simple_cta {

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
constexpr cl_bool CL_TRUE = 1;
constexpr cl_command_queue_info CL_QUEUE_CONTEXT = 0x1090;
constexpr cl_command_queue_info CL_QUEUE_DEVICE = 0x1091;
constexpr cl_mem_flags CL_MEM_READ_ONLY = (1ULL << 2);

using pfn_clGetCommandQueueInfo = cl_int(CTA_CL_CALL*)(cl_command_queue, cl_command_queue_info, size_t, void*, size_t*);
using pfn_clCreateBuffer = cl_mem(CTA_CL_CALL*)(cl_context, cl_mem_flags, size_t, void*, cl_int*);
using pfn_clReleaseMemObject = cl_int(CTA_CL_CALL*)(cl_mem);
using pfn_clCreateProgramWithSource = cl_program(CTA_CL_CALL*)(cl_context, cl_uint, const char**, const size_t*, cl_int*);
using pfn_clBuildProgram = cl_int(CTA_CL_CALL*)(cl_program, cl_uint, const cl_device_id*, const char*, void(CTA_CL_CALL*)(cl_program, void*), void*);
using pfn_clReleaseProgram = cl_int(CTA_CL_CALL*)(cl_program);
using pfn_clCreateKernel = cl_kernel(CTA_CL_CALL*)(cl_program, const char*, cl_int*);
using pfn_clSetKernelArg = cl_int(CTA_CL_CALL*)(cl_kernel, cl_uint, size_t, const void*);
using pfn_clEnqueueNDRangeKernel = cl_int(CTA_CL_CALL*)(cl_command_queue, cl_kernel, cl_uint, const size_t*, const size_t*, const size_t*, cl_uint, const cl_event*, cl_event*);
using pfn_clEnqueueWriteBuffer = cl_int(CTA_CL_CALL*)(cl_command_queue, cl_mem, cl_bool, size_t, size_t, const void*, cl_uint, const cl_event*, cl_event*);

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
    auto loadSym = [&](const char* name) -> void* { return reinterpret_cast<void*>(GetProcAddress(lib, name)); };
#else
    void* lib = dlopen("libOpenCL.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!lib) lib = dlopen("libOpenCL.so", RTLD_LAZY | RTLD_LOCAL);
    if (!lib) return nullptr;
    auto loadSym = [&](const char* name) -> void* { return dlsym(lib, name); };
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

static const char* kCtaOpenCLSrc = R"(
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

inline float4 sampleCardBilinear(__global const float4* tex, int W, int H, float sx, float sy) {
    if (sx < -0.5f || sy < -0.5f || sx > (float)W - 0.5f || sy > (float)H - 0.5f) {
        return (float4)(0.0f);
    }
    sx = clamp(sx, 0.0f, (float)(W - 1));
    sy = clamp(sy, 0.0f, (float)(H - 1));
    int x0 = (int)floor(sx);
    int y0 = (int)floor(sy);
    int x1 = min(x0 + 1, W - 1);
    int y1 = min(y0 + 1, H - 1);
    float fx = sx - (float)x0;
    float fy = sy - (float)y0;
    return mix(mix(tex[y0 * W + x0], tex[y0 * W + x1], fx),
               mix(tex[y1 * W + x0], tex[y1 * W + x1], fx), fy);
}

__kernel void CtaGenerateKernel(
    __global float* dst,
    __global const float4* cardTex,
    __global const float* sampleData,
    int width, int height, int dstRowFloats,
    int texW, int texH, float texPadPx,
    float borderPx, float borderR, float borderG, float borderB,
    float shadowStrength, float shadowOffsetY, float shadowTightSigma, float shadowWideSigma,
    int mbSamples)
{
    int x = (int)get_global_id(0);
    int y = (int)get_global_id(1);
    if (x >= width || y >= height) return;

    int ty = height - 1 - y;
    int dstIdx = y * dstRowFloats + x * 4;

    float cardBaseW = (float)texW - 2.0f * texPadPx;
    float cardBaseH = (float)texH - 2.0f * texPadPx;

    float4 acc = (float4)(0.0f);
    int nSamp = max(1, mbSamples);
    for (int sIdx = 0; sIdx < nSamp; ++sIdx) {
        int base = sIdx * 8;
        float cx = sampleData[base + 0];
        float cy = sampleData[base + 1];
        float halfW = sampleData[base + 2];
        float halfH = sampleData[base + 3];
        float cornerRadius = sampleData[base + 4];
        float cardOpacity = sampleData[base + 5];
        float borderTrace = sampleData[base + 6];
        float borderOpacity = sampleData[base + 7];

        if (cardOpacity <= 0.001f && borderOpacity <= 0.001f) continue;

        float lx = (float)x + 0.5f - cx;
        float ly = (float)ty + 0.5f - cy;
        float aaW = 0.85f;

        float sdf = roundedBoxSDF((float2)(lx, ly), (float2)(halfW, halfH), cornerRadius);
        float cardMask = 1.0f - smoothstep(-aaW, aaW, sdf);
        float borderOuter = (borderPx > 0.05f)
            ? (1.0f - smoothstep(borderPx - aaW, borderPx + aaW, sdf))
            : cardMask;
        float borderMask = clamp(borderOuter - cardMask, 0.0f, 1.0f);

        float drawnBorderMask = borderMask;
        float tipBoost = 0.0f;
        if (borderPx > 0.05f && borderOpacity > 0.001f && borderTrace < 0.999f) {
            if (borderTrace <= 0.001f) {
                drawnBorderMask = 0.0f;
            } else {
                float halfB = borderPx * 0.5f;
                float cHW = halfW + halfB;
                float cHH = halfH + halfB;
                float cR = cornerRadius + halfB;
                float2 pt = roundedBoxPerimPos(lx, ly, cHW, cHH, cR);
                float headPx = borderTrace * pt.y;

                float distCurve = 1e6f;
                if (pt.x <= headPx) distCurve = fabs(roundedBoxSDF((float2)(lx, ly), (float2)(cHW, cHH), cR));
                float2 pStart = pointOnRoundedBoxPerim(0.0f, cHW, cHH, cR);
                float2 pEnd = pointOnRoundedBoxPerim(headPx, cHW, cHH, cR);
                float distEnd = fmin(length((float2)(lx, ly) - pStart), length((float2)(lx, ly) - pEnd));
                distCurve = fmin(distCurve, distEnd);

                drawnBorderMask = 1.0f - smoothstep(halfB - aaW, halfB + aaW, distCurve);
                float tipDist = length((float2)(lx, ly) - pEnd);
                float tipSig = fmax(2.0f, borderPx * 3.0f);
                tipBoost = exp(-(tipDist * tipDist) / (tipSig * tipSig)) *
                           (1.0f - smoothstep(0.92f, 1.0f, borderTrace));
            }
        }

        float shadowAlpha = 0.0f;
        if (shadowStrength > 0.001f) {
            float sLx = lx;
            float sLy = ly - shadowOffsetY;
            if (cardOpacity > 0.001f) {
                float sSdf = roundedBoxSDF((float2)(sLx, sLy), (float2)(halfW + borderPx, halfH + borderPx), cornerRadius + borderPx);
                float dOut = fmax(0.0f, sSdf);
                float sTight = exp(-(dOut * dOut) / (2.0f * shadowTightSigma * shadowTightSigma));
                float sWide = exp(-(dOut * dOut) / (2.0f * shadowWideSigma * shadowWideSigma));
                shadowAlpha = fmax(shadowAlpha, shadowStrength * (0.42f * sTight + 0.18f * sWide) * cardOpacity);
            }
            if (borderPx > 0.05f && borderOpacity > 0.001f && borderTrace > 0.001f && cardOpacity < 0.999f) {
                float halfB = borderPx * 0.5f;
                float cHW = halfW + halfB;
                float cHH = halfH + halfB;
                float cR = cornerRadius + halfB;
                float distCurve = fabs(roundedBoxSDF((float2)(sLx, sLy), (float2)(cHW, cHH), cR));
                if (borderTrace < 0.999f) {
                    float2 sPt = roundedBoxPerimPos(sLx, sLy, cHW, cHH, cR);
                    float headPx = borderTrace * sPt.y;
                    float2 pStart = pointOnRoundedBoxPerim(0.0f, cHW, cHH, cR);
                    float2 pEnd = pointOnRoundedBoxPerim(headPx, cHW, cHH, cR);
                    float distEnd = fmin(length((float2)(sLx, sLy) - pStart), length((float2)(sLx, sLy) - pEnd));
                    distCurve = (sPt.x <= headPx) ? fmin(distCurve, distEnd) : distEnd;
                }
                float dStroke = fmax(0.0f, distCurve - halfB);
                float stTight = exp(-(dStroke * dStroke) / (2.0f * shadowTightSigma * shadowTightSigma));
                float stWide = exp(-(dStroke * dStroke) / (2.0f * shadowWideSigma * shadowWideSigma));
                shadowAlpha = fmax(shadowAlpha, shadowStrength * (0.42f * stTight + 0.18f * stWide) * borderOpacity);
            }
        }

        float4 cardSample = (float4)(0.0f);
        if (cardOpacity > 0.001f) {
            float sx = texPadPx + ((lx / fmax(1.0f, 2.0f * halfW)) + 0.5f) * cardBaseW;
            float sy = texPadPx + ((ly / fmax(1.0f, 2.0f * halfH)) + 0.5f) * cardBaseH;
            cardSample = sampleCardBilinear(cardTex, texW, texH, sx, sy) * cardOpacity;
        }

        float4 cur = (float4)(0.0f, 0.0f, 0.0f, shadowAlpha);
        float baseA = (borderPx > 0.05f)
            ? ((borderTrace >= 0.999f)
                ? fmax(drawnBorderMask * borderOpacity, borderOuter * cardOpacity)
                : (drawnBorderMask * borderOpacity))
            : 0.0f;
        if (baseA > 0.0005f) {
            float3 bCol = fmin((float3)(1.0f), (float3)(borderR, borderG, borderB) + (float3)(tipBoost * 0.45f));
            float invB = 1.0f - baseA;
            cur = (float4)(bCol * baseA + cur.xyz * invB, baseA + cur.w * invB);
        }
        if (cardSample.w > 0.0005f) {
            float invC = 1.0f - cardSample.w;
            cur = (float4)(cardSample.xyz + cur.xyz * invC, cardSample.w + cur.w * invC);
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

struct CLContextState {
    cl_program program = nullptr;
    cl_kernel genKernel = nullptr;
    cl_mem cardBuf = nullptr;
    size_t cardBufBytes = 0;
    cl_mem sampleBuf = nullptr;
};

std::mutex gClStateMutex;
std::unordered_map<cl_context, CLContextState> gClStates;

bool ensureContextStateLocked(const OpenCLApi* api, cl_context ctx, cl_device_id dev, CLContextState& st) {
    if (st.genKernel && st.sampleBuf) return true;
    cl_int err = CL_SUCCESS;
    const char* srcPtr = kCtaOpenCLSrc;
    const size_t srcLen = std::strlen(kCtaOpenCLSrc);
    st.program = api->createProgramWithSource(ctx, 1, &srcPtr, &srcLen, &err);
    if (!st.program || err != CL_SUCCESS) return false;
    err = api->buildProgram(st.program, 1, &dev, "-cl-fast-relaxed-math", nullptr, nullptr);
    if (err != CL_SUCCESS) {
        api->releaseProgram(st.program);
        st.program = nullptr;
        return false;
    }
    st.genKernel = api->createKernel(st.program, "CtaGenerateKernel", &err);
    if (!st.genKernel || err != CL_SUCCESS) return false;
    st.sampleBuf = api->createBuffer(ctx, CL_MEM_READ_ONLY, sizeof(float) * 8 * kMaxMotionBlurSamples, nullptr, &err);
    return (st.sampleBuf != nullptr && err == CL_SUCCESS);
}

} // namespace

bool isOpenCLAvailable() {
    return loadOpenCLApi() != nullptr;
}

bool runOpenCLCta(
    void* clCommandQueue,
    const OpenCLBufferDesc& dst,
    const CtaParams& params,
    CtaCache* cache
) {
    const OpenCLApi* api = loadOpenCLApi();
    if (!api || !clCommandQueue || !dst.clMem || dst.width <= 0 || dst.height <= 0) return false;

    auto queue = static_cast<cl_command_queue>(clCommandQueue);
    cl_context ctx = nullptr;
    cl_device_id dev = nullptr;
    if (api->getCommandQueueInfo(queue, CL_QUEUE_CONTEXT, sizeof(ctx), &ctx, nullptr) != CL_SUCCESS || !ctx) return false;
    if (api->getCommandQueueInfo(queue, CL_QUEUE_DEVICE, sizeof(dev), &dev, nullptr) != CL_SUCCESS || !dev) return false;

    CtaUniforms u = buildCtaUniforms(dst.width, dst.height, dst.rowFloats, params);
    cv::Mat cardTex = renderCtaCardTexture(u, params, cache);
    if (cardTex.empty() || !cardTex.isContinuous()) cardTex = cardTex.clone();
    const size_t texBytes = static_cast<size_t>(u.texW) * static_cast<size_t>(u.texH) * 4u * sizeof(float);

    float sampleData[8 * kMaxMotionBlurSamples] = {};
    for (int i = 0; i < kMaxMotionBlurSamples; ++i) {
        sampleData[i * 8 + 0] = u.samples[i].cx;
        sampleData[i * 8 + 1] = u.samples[i].cy;
        sampleData[i * 8 + 2] = u.samples[i].halfW;
        sampleData[i * 8 + 3] = u.samples[i].halfH;
        sampleData[i * 8 + 4] = u.samples[i].cornerRadius;
        sampleData[i * 8 + 5] = u.samples[i].cardOpacity;
        sampleData[i * 8 + 6] = u.samples[i].borderTrace;
        sampleData[i * 8 + 7] = u.samples[i].borderOpacity;
    }

    std::lock_guard<std::mutex> lock(gClStateMutex);
    CLContextState& st = gClStates[ctx];
    if (!ensureContextStateLocked(api, ctx, dev, st)) return false;

    cl_int err = CL_SUCCESS;
    if (!st.cardBuf || st.cardBufBytes < texBytes) {
        if (st.cardBuf) api->releaseMemObject(st.cardBuf);
        st.cardBuf = api->createBuffer(ctx, CL_MEM_READ_ONLY, texBytes, nullptr, &err);
        if (!st.cardBuf || err != CL_SUCCESS) {
            st.cardBuf = nullptr;
            st.cardBufBytes = 0;
            return false;
        }
        st.cardBufBytes = texBytes;
    }

    if (api->enqueueWriteBuffer(queue, st.cardBuf, CL_TRUE, 0, texBytes, cardTex.data, 0, nullptr, nullptr) != CL_SUCCESS) return false;
    if (api->enqueueWriteBuffer(queue, st.sampleBuf, CL_TRUE, 0, sizeof(sampleData), sampleData, 0, nullptr, nullptr) != CL_SUCCESS) return false;

    auto dstMem = static_cast<cl_mem>(dst.clMem);
    cl_uint arg = 0;
    auto setArg = [&](const auto& v) -> bool {
        return api->setKernelArg(st.genKernel, arg++, sizeof(v), &v) == CL_SUCCESS;
    };
    bool ok =
        setArg(dstMem) && setArg(st.cardBuf) && setArg(st.sampleBuf) &&
        setArg(u.width) && setArg(u.height) && setArg(u.dstRowFloats) &&
        setArg(u.texW) && setArg(u.texH) && setArg(u.texPadPx) &&
        setArg(u.borderPx) && setArg(u.borderR) && setArg(u.borderG) && setArg(u.borderB) &&
        setArg(u.shadowStrength) && setArg(u.shadowOffsetY) && setArg(u.shadowTightSigma) && setArg(u.shadowWideSigma) &&
        setArg(u.mbSamples);
    if (!ok) return false;

    const size_t globalSize[2] = { static_cast<size_t>(dst.width), static_cast<size_t>(dst.height) };
    return api->enqueueNDRangeKernel(queue, st.genKernel, 2, nullptr, globalSize, nullptr, 0, nullptr, nullptr) == CL_SUCCESS;
}

} // namespace simple_cta
