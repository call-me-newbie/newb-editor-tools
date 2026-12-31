#include "opencl_backend.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(_WIN32) || defined(_WIN64)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #define SIMPLE_CL_API_CALL __stdcall
#else
  #include <dlfcn.h>
  #define SIMPLE_CL_API_CALL
#endif

namespace hybrid_deflicker {

namespace {

// Self-contained OpenCL 1.1 ABI types & constants (zero external SDK dependency)
using cl_int = int32_t;
using cl_uint = uint32_t;
using cl_ulong = uint64_t;
using cl_bool = cl_uint;
using cl_bitfield = cl_ulong;
using cl_mem_flags = cl_bitfield;
using cl_command_queue_info = cl_uint;
using cl_program_build_info = cl_uint;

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
constexpr cl_bool CL_TRUE = 1;
constexpr cl_command_queue_info CL_QUEUE_CONTEXT = 0x1090;
constexpr cl_command_queue_info CL_QUEUE_DEVICE = 0x1091;
constexpr cl_mem_flags CL_MEM_READ_WRITE = (1ULL << 0);
constexpr cl_mem_flags CL_MEM_WRITE_ONLY = (1ULL << 1);
constexpr cl_mem_flags CL_MEM_READ_ONLY = (1ULL << 2);
constexpr cl_mem_flags CL_MEM_COPY_HOST_PTR = (1ULL << 5);
constexpr cl_program_build_info CL_PROGRAM_BUILD_LOG = 0x1183;

using pfn_clGetCommandQueueInfo = cl_int(SIMPLE_CL_API_CALL*)(
    cl_command_queue, cl_command_queue_info, size_t, void*, size_t*);
using pfn_clCreateBuffer = cl_mem(SIMPLE_CL_API_CALL*)(
    cl_context, cl_mem_flags, size_t, void*, cl_int*);
using pfn_clReleaseMemObject = cl_int(SIMPLE_CL_API_CALL*)(cl_mem);
using pfn_clCreateProgramWithSource = cl_program(SIMPLE_CL_API_CALL*)(
    cl_context, cl_uint, const char**, const size_t*, cl_int*);
using pfn_clBuildProgram = cl_int(SIMPLE_CL_API_CALL*)(
    cl_program, cl_uint, const cl_device_id*, const char*,
    void(SIMPLE_CL_API_CALL*)(cl_program, void*), void*);
using pfn_clGetProgramBuildInfo = cl_int(SIMPLE_CL_API_CALL*)(
    cl_program, cl_device_id, cl_program_build_info, size_t, void*, size_t*);
using pfn_clReleaseProgram = cl_int(SIMPLE_CL_API_CALL*)(cl_program);
using pfn_clCreateKernel = cl_kernel(SIMPLE_CL_API_CALL*)(
    cl_program, const char*, cl_int*);
using pfn_clReleaseKernel = cl_int(SIMPLE_CL_API_CALL*)(cl_kernel);
using pfn_clSetKernelArg = cl_int(SIMPLE_CL_API_CALL*)(
    cl_kernel, cl_uint, size_t, const void*);
using pfn_clEnqueueNDRangeKernel = cl_int(SIMPLE_CL_API_CALL*)(
    cl_command_queue, cl_kernel, cl_uint, const size_t*, const size_t*,
    const size_t*, cl_uint, const cl_event*, cl_event*);
using pfn_clEnqueueReadBuffer = cl_int(SIMPLE_CL_API_CALL*)(
    cl_command_queue, cl_mem, cl_bool, size_t, size_t, void*,
    cl_uint, const cl_event*, cl_event*);
using pfn_clReleaseEvent = cl_int(SIMPLE_CL_API_CALL*)(cl_event);

struct OpenCLApi {
    bool attempted = false;
    bool loaded = false;
    pfn_clGetCommandQueueInfo getCommandQueueInfo = nullptr;
    pfn_clCreateBuffer createBuffer = nullptr;
    pfn_clReleaseMemObject releaseMemObject = nullptr;
    pfn_clCreateProgramWithSource createProgramWithSource = nullptr;
    pfn_clBuildProgram buildProgram = nullptr;
    pfn_clGetProgramBuildInfo getProgramBuildInfo = nullptr;
    pfn_clReleaseProgram releaseProgram = nullptr;
    pfn_clCreateKernel createKernel = nullptr;
    pfn_clReleaseKernel releaseKernel = nullptr;
    pfn_clSetKernelArg setKernelArg = nullptr;
    pfn_clEnqueueNDRangeKernel enqueueNDRangeKernel = nullptr;
    pfn_clEnqueueReadBuffer enqueueReadBuffer = nullptr;
    pfn_clReleaseEvent releaseEvent = nullptr;
};

std::mutex gClApiMutex;
OpenCLApi gClApi;

const OpenCLApi* loadOpenCLApi() {
    std::lock_guard<std::mutex> lock(gClApiMutex);
    if (gClApi.attempted) {
        return gClApi.loaded ? &gClApi : nullptr;
    }
    gClApi.attempted = true;

#if defined(_WIN32) || defined(_WIN64)
    HMODULE lib = LoadLibraryA("OpenCL.dll");
    if (!lib) return nullptr;
    auto sym = [&](const char* name) -> void* {
        return reinterpret_cast<void*>(GetProcAddress(lib, name));
    };
#elif defined(__APPLE__)
    void* lib = dlopen("/System/Library/Frameworks/OpenCL.framework/OpenCL", RTLD_LAZY | RTLD_LOCAL);
    if (!lib) return nullptr;
    auto sym = [&](const char* name) -> void* {
        return dlsym(lib, name);
    };
#else
    void* lib = dlopen("libOpenCL.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!lib) lib = dlopen("libOpenCL.so", RTLD_LAZY | RTLD_LOCAL);
    if (!lib) return nullptr;
    auto sym = [&](const char* name) -> void* {
        return dlsym(lib, name);
    };
#endif

    gClApi.getCommandQueueInfo = reinterpret_cast<pfn_clGetCommandQueueInfo>(sym("clGetCommandQueueInfo"));
    gClApi.createBuffer = reinterpret_cast<pfn_clCreateBuffer>(sym("clCreateBuffer"));
    gClApi.releaseMemObject = reinterpret_cast<pfn_clReleaseMemObject>(sym("clReleaseMemObject"));
    gClApi.createProgramWithSource = reinterpret_cast<pfn_clCreateProgramWithSource>(sym("clCreateProgramWithSource"));
    gClApi.buildProgram = reinterpret_cast<pfn_clBuildProgram>(sym("clBuildProgram"));
    gClApi.getProgramBuildInfo = reinterpret_cast<pfn_clGetProgramBuildInfo>(sym("clGetProgramBuildInfo"));
    gClApi.releaseProgram = reinterpret_cast<pfn_clReleaseProgram>(sym("clReleaseProgram"));
    gClApi.createKernel = reinterpret_cast<pfn_clCreateKernel>(sym("clCreateKernel"));
    gClApi.releaseKernel = reinterpret_cast<pfn_clReleaseKernel>(sym("clReleaseKernel"));
    gClApi.setKernelArg = reinterpret_cast<pfn_clSetKernelArg>(sym("clSetKernelArg"));
    gClApi.enqueueNDRangeKernel = reinterpret_cast<pfn_clEnqueueNDRangeKernel>(sym("clEnqueueNDRangeKernel"));
    gClApi.enqueueReadBuffer = reinterpret_cast<pfn_clEnqueueReadBuffer>(sym("clEnqueueReadBuffer"));
    gClApi.releaseEvent = reinterpret_cast<pfn_clReleaseEvent>(sym("clReleaseEvent"));

    gClApi.loaded = (
        gClApi.getCommandQueueInfo && gClApi.createBuffer && gClApi.releaseMemObject &&
        gClApi.createProgramWithSource && gClApi.buildProgram && gClApi.getProgramBuildInfo &&
        gClApi.releaseProgram && gClApi.createKernel && gClApi.releaseKernel &&
        gClApi.setKernelArg && gClApi.enqueueNDRangeKernel && gClApi.enqueueReadBuffer &&
        gClApi.releaseEvent
    );
    return gClApi.loaded ? &gClApi : nullptr;
}

const char* kOpenCLKernelSource = R"OPENCL(
inline float smoothstepF(float e0, float e1, float x) {
    float denom = e1 - e0;
    if (fabs(denom) < 1e-8f) return (x >= e1) ? 1.0f : 0.0f;
    float t = clamp((x - e0) / denom, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Anti-aliased 4x4 stratified float4 downsample RGBA32F -> luma float [0..255]
__kernel void DownsampleLumaKernel(
    int srcW,
    int srcH,
    int srcRowFloats,
    int dstW,
    int dstH,
    __global const float* srcRGBA,
    __global float* dstLuma)
{
    int gx = (int)get_global_id(0);
    int gy = (int)get_global_id(1);
    if (gx >= dstW || gy >= dstH) return;

    float sx_ratio = (float)srcW / (float)dstW;
    float sy_ratio = (float)srcH / (float)dstH;
    float3 lumaW = (float3)(0.2126f, 0.7152f, 0.0722f);

    int xs[4];
    int ys[4];
    for (int i = 0; i < 4; ++i) {
        float off = ((float)i + 0.5f) * 0.25f;
        xs[i] = clamp((int)floor(((float)gx + off) * sx_ratio), 0, srcW - 1);
        ys[i] = clamp((int)floor(((float)gy + off) * sy_ratio), 0, srcH - 1);
    }

    float3 sum = (float3)(0.0f, 0.0f, 0.0f);
    for (int j = 0; j < 4; ++j) {
        int r = ys[j] * srcRowFloats;
        for (int i = 0; i < 4; ++i) {
            int idx = r + xs[i] * 4;
            sum += clamp((float3)(srcRGBA[idx], srcRGBA[idx + 1], srcRGBA[idx + 2]), 0.0f, 1.0f);
        }
    }

    dstLuma[gy * dstW + gx] = dot(sum, lumaW) * (255.0f / 16.0f);
}

inline float4 sampleBilinearFlow4(__global const float4* buf, int fw, int fh, float u, float v) {
    float x = clamp(u * (float)fw - 0.5f, 0.0f, (float)(fw - 1));
    float y = clamp(v * (float)fh - 0.5f, 0.0f, (float)(fh - 1));
    int x0 = (int)floor(x);
    int y0 = (int)floor(y);
    int x1 = min(x0 + 1, fw - 1);
    int y1 = min(y0 + 1, fh - 1);
    float wx = x - (float)x0;
    float wy = y - (float)y0;

    float4 v00 = buf[y0 * fw + x0];
    float4 v10 = buf[y0 * fw + x1];
    float4 v01 = buf[y1 * fw + x0];
    float4 v11 = buf[y1 * fw + x1];
    return mix(mix(v00, v10, wx), mix(v01, v11, wx), wy);
}

inline float3 loadRGBClamped(__global const float* img, int w, int h, int rowFloats, int x, int y) {
    int cx = clamp(x, 0, w - 1);
    int cy = clamp(y, 0, h - 1);
    int idx = cy * rowFloats + cx * 4;
    return (float3)(img[idx], img[idx + 1], img[idx + 2]);
}

inline float3 sampleBilinearRGB(__global const float* img, int w, int h, int rowFloats, float sx, float sy) {
    float x = clamp(sx, 0.0f, (float)(w - 1));
    float y = clamp(sy, 0.0f, (float)(h - 1));
    int x0 = (int)floor(x);
    int y0 = (int)floor(y);
    int x1 = min(x0 + 1, w - 1);
    int y1 = min(y0 + 1, h - 1);
    float wx = x - (float)x0;
    float wy = y - (float)y0;

    int i00 = y0 * rowFloats + x0 * 4;
    int i10 = y0 * rowFloats + x1 * 4;
    int i01 = y1 * rowFloats + x0 * 4;
    int i11 = y1 * rowFloats + x1 * 4;

    float3 c00 = (float3)(img[i00], img[i00 + 1], img[i00 + 2]);
    float3 c10 = (float3)(img[i10], img[i10 + 1], img[i10 + 2]);
    float3 c01 = (float3)(img[i01], img[i01 + 1], img[i01 + 2]);
    float3 c11 = (float3)(img[i11], img[i11 + 1], img[i11 + 2]);
    return mix(mix(c00, c10, wx), mix(c01, c11, wx), wy);
}

// Crisp overshoot-free Catmull-Rom 4x4 bicubic sampler
inline float3 sampleBicubicRGB(__global const float* img, int w, int h, int rowFloats, float sx, float sy) {
    float x = clamp(sx, 0.0f, (float)(w - 1));
    float y = clamp(sy, 0.0f, (float)(h - 1));
    int x0 = (int)floor(x);
    int y0 = (int)floor(y);
    float tx = x - (float)x0;
    float ty = y - (float)y0;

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

    float3 acc = (float3)(0.0f, 0.0f, 0.0f);
    float3 min2 = (float3)(1e30f, 1e30f, 1e30f);
    float3 max2 = (float3)(-1e30f, -1e30f, -1e30f);

    for (int j = 0; j < 4; ++j) {
        int row = ys[j] * rowFloats;
        int i0 = row + xs[0] * 4;
        int i1 = row + xs[1] * 4;
        int i2 = row + xs[2] * 4;
        int i3 = row + xs[3] * 4;

        float3 c0 = (float3)(img[i0], img[i0 + 1], img[i0 + 2]);
        float3 c1 = (float3)(img[i1], img[i1 + 1], img[i1 + 2]);
        float3 c2 = (float3)(img[i2], img[i2 + 1], img[i2 + 2]);
        float3 c3 = (float3)(img[i3], img[i3 + 1], img[i3 + 2]);

        if (j == 1 || j == 2) {
            min2 = fmin(min2, fmin(c1, c2));
            max2 = fmax(max2, fmax(c1, c2));
        }

        float3 rowVal = c0 * wx0 + c1 * wx1 + c2 * wx2 + c3 * wx3;
        acc += rowVal * wys[j];
    }

    return fmin(fmax(acc, min2), max2);
}

__kernel void MotionCompBlendKernel(
    int width,
    int height,
    int dstRowFloats,
    int currRowFloats,
    int prev1RowFloats,
    int next1RowFloats,
    int prev2RowFloats,
    int next2RowFloats,
    int flowW,
    int flowH,
    int hasM1,
    int hasP1,
    int hasM2,
    int hasP2,
    int applyStrengthDirectly,
    float strength,
    float deadzoneSq,
    __global const float* currImg,
    __global const float* prev1Img,
    __global const float* next1Img,
    __global const float* prev2Img,
    __global const float* next2Img,
    __global const float4* m1FwBuf,
    __global const float4* p1FwBuf,
    __global const float4* m2FwBuf,
    __global const float4* p2FwBuf,
    __global float* dstImg)
{
    int x = (int)get_global_id(0);
    int y = (int)get_global_id(1);
    if (x >= width || y >= height) return;

    int cIdx = y * currRowFloats + x * 4;
    float3 cRGB = (float3)(currImg[cIdx], currImg[cIdx + 1], currImg[cIdx + 2]);
    float cA = currImg[cIdx + 3];

    float u = ((float)x + 0.5f) / (float)width;
    float v = ((float)y + 0.5f) / (float)height;

    float3 acc = cRGB;
    float den = 1.0f;

    if (hasM1 != 0) {
        float4 fw = sampleBilinearFlow4(m1FwBuf, flowW, flowH, u, v);
        float fx = fw.x, fy = fw.y, w = fw.z;
        if (fx * fx + fy * fy < deadzoneSq) { fx = 0.0f; fy = 0.0f; }
        float3 nRGB = sampleBicubicRGB(prev1Img, width, height, prev1RowFloats, (float)x + fx, (float)y + fy);
        acc += w * nRGB;
        den += w;
    }

    if (hasP1 != 0) {
        float4 fw = sampleBilinearFlow4(p1FwBuf, flowW, flowH, u, v);
        float fx = fw.x, fy = fw.y, w = fw.z;
        if (fx * fx + fy * fy < deadzoneSq) { fx = 0.0f; fy = 0.0f; }
        float3 nRGB = sampleBicubicRGB(next1Img, width, height, next1RowFloats, (float)x + fx, (float)y + fy);
        acc += w * nRGB;
        den += w;
    }

    if (hasM2 != 0) {
        float4 fw = sampleBilinearFlow4(m2FwBuf, flowW, flowH, u, v);
        float fx = fw.x, fy = fw.y, w = fw.z;
        if (w > 1e-4f) {
            if (fx * fx + fy * fy < deadzoneSq) { fx = 0.0f; fy = 0.0f; }
            float3 nRGB = sampleBilinearRGB(prev2Img, width, height, prev2RowFloats, (float)x + fx, (float)y + fy);
            acc += w * nRGB;
            den += w;
        }
    }

    if (hasP2 != 0) {
        float4 fw = sampleBilinearFlow4(p2FwBuf, flowW, flowH, u, v);
        float fx = fw.x, fy = fw.y, w = fw.z;
        if (w > 1e-4f) {
            if (fx * fx + fy * fy < deadzoneSq) { fx = 0.0f; fy = 0.0f; }
            float3 nRGB = sampleBilinearRGB(next2Img, width, height, next2RowFloats, (float)x + fx, (float)y + fy);
            acc += w * nRGB;
            den += w;
        }
    }

    float3 deflick = acc / max(den, 1e-6f);
    float3 outRGB = (applyStrengthDirectly != 0) ? mix(cRGB, deflick, strength) : deflick;

    int dIdx = y * dstRowFloats + x * 4;
    dstImg[dIdx + 0] = outRGB.x;
    dstImg[dIdx + 1] = outRGB.y;
    dstImg[dIdx + 2] = outRGB.z;
    dstImg[dIdx + 3] = cA;
}

__kernel void DownsampleLowFreqPairKernel(
    int srcW,
    int srcH,
    int currRowFloats,
    int defRowFloats,
    int lowW,
    int lowH,
    __global const float* currImg,
    __global const float* defImg,
    __global float4* lowC,
    __global float4* lowD)
{
    int lx = (int)get_global_id(0);
    int ly = (int)get_global_id(1);
    if (lx >= lowW || ly >= lowH) return;

    float sx_ratio = (float)srcW / (float)lowW;
    float sy_ratio = (float)srcH / (float)lowH;

    int xA = clamp((int)floor(((float)lx + 0.25f) * sx_ratio), 0, srcW - 1);
    int xB = clamp((int)floor(((float)lx + 0.75f) * sx_ratio), 0, srcW - 1);
    int yA = clamp((int)floor(((float)ly + 0.25f) * sy_ratio), 0, srcH - 1);
    int yB = clamp((int)floor(((float)ly + 0.75f) * sy_ratio), 0, srcH - 1);

    int rCA = yA * currRowFloats, rCB = yB * currRowFloats;
    int rDA = yA * defRowFloats,  rDB = yB * defRowFloats;

    int iC00 = rCA + xA * 4, iC10 = rCA + xB * 4, iC01 = rCB + xA * 4, iC11 = rCB + xB * 4;
    int iD00 = rDA + xA * 4, iD10 = rDA + xB * 4, iD01 = rDB + xA * 4, iD11 = rDB + xB * 4;

    float3 sumC = (float3)(currImg[iC00], currImg[iC00 + 1], currImg[iC00 + 2])
                + (float3)(currImg[iC10], currImg[iC10 + 1], currImg[iC10 + 2])
                + (float3)(currImg[iC01], currImg[iC01 + 1], currImg[iC01 + 2])
                + (float3)(currImg[iC11], currImg[iC11 + 1], currImg[iC11 + 2]);
    float3 sumD = (float3)(defImg[iD00], defImg[iD00 + 1], defImg[iD00 + 2])
                + (float3)(defImg[iD10], defImg[iD10 + 1], defImg[iD10 + 2])
                + (float3)(defImg[iD01], defImg[iD01 + 1], defImg[iD01 + 2])
                + (float3)(defImg[iD11], defImg[iD11 + 1], defImg[iD11 + 2]);

    int outIdx = ly * lowW + lx;
    lowC[outIdx] = (float4)(sumC * 0.25f, 0.0f);
    lowD[outIdx] = (float4)(sumD * 0.25f, 0.0f);
}

__kernel void BlurLowFreqHKernel(
    int width,
    int height,
    __global const float4* inC,
    __global const float4* inD,
    __global float4* outC,
    __global float4* outD)
{
    int x = (int)get_global_id(0);
    int y = (int)get_global_id(1);
    if (x >= width || y >= height) return;

    int row = y * width;
    int xm2 = max(x - 2, 0);
    int xm1 = max(x - 1, 0);
    int xp1 = min(x + 1, width - 1);
    int xp2 = min(x + 2, width - 1);

    outC[row + x] = 0.0625f * inC[row + xm2] + 0.25f * inC[row + xm1] + 0.375f * inC[row + x]
                  + 0.25f * inC[row + xp1] + 0.0625f * inC[row + xp2];
    outD[row + x] = 0.0625f * inD[row + xm2] + 0.25f * inD[row + xm1] + 0.375f * inD[row + x]
                  + 0.25f * inD[row + xp1] + 0.0625f * inD[row + xp2];
}

__kernel void BlurLowFreqVKernel(
    int width,
    int height,
    __global const float4* inC,
    __global const float4* inD,
    __global float4* outC,
    __global float4* outD)
{
    int x = (int)get_global_id(0);
    int y = (int)get_global_id(1);
    if (x >= width || y >= height) return;

    int ym2 = max(y - 2, 0) * width + x;
    int ym1 = max(y - 1, 0) * width + x;
    int y0  = y * width + x;
    int yp1 = min(y + 1, height - 1) * width + x;
    int yp2 = min(y + 2, height - 1) * width + x;

    outC[y0] = 0.0625f * inC[ym2] + 0.25f * inC[ym1] + 0.375f * inC[y0]
             + 0.25f * inC[yp1] + 0.0625f * inC[yp2];
    outD[y0] = 0.0625f * inD[ym2] + 0.25f * inD[ym1] + 0.375f * inD[y0]
             + 0.25f * inD[yp1] + 0.0625f * inD[yp2];
}

__kernel void DetailRestoreKernel(
    int width,
    int height,
    int currRowFloats,
    int dstRowFloats,
    int lowW,
    int lowH,
    float strength,
    float keepSharpness,
    __global const float* currImg,
    __global const float4* lowC,
    __global const float4* lowD,
    __global float* dstImg)
{
    int x = (int)get_global_id(0);
    int y = (int)get_global_id(1);
    if (x >= width || y >= height) return;

    int cIdx = y * currRowFloats + x * 4;
    int dIdx = y * dstRowFloats + x * 4;

    float3 cRGB = (float3)(currImg[cIdx], currImg[cIdx + 1], currImg[cIdx + 2]);
    float  cA   = currImg[cIdx + 3];
    float3 dRGB = (float3)(dstImg[dIdx],  dstImg[dIdx + 1],  dstImg[dIdx + 2]);

    float u = ((float)x + 0.5f) / (float)width;
    float v = ((float)y + 0.5f) / (float)height;

    float3 lC = sampleBilinearFlow4(lowC, lowW, lowH, u, v).xyz;
    float3 lD = sampleBilinearFlow4(lowD, lowW, lowH, u, v).xyz;

    float3 lumaW = (float3)(0.2126f, 0.7152f, 0.0722f);
    float lumC  = max(dot(cRGB, lumaW), 0.0f);
    float lumD  = max(dot(dRGB, lumaW), 0.0f);
    float lumLC = max(dot(lC,   lumaW), 0.0f);
    float lumLD = max(dot(lD,   lumaW), 0.0f);

    float rLuma = clamp((lumLD + 0.04f) / (lumLC + 0.04f), 0.35f, 2.2f);
    float3 cSharp = lD + (cRGB - lC) * rLuma;
    cSharp = fmax(cSharp, fmin(fmin(cRGB, dRGB), (float3)(0.0f, 0.0f, 0.0f)));

    float relFlicker = fabs(lumLD - lumLC) / (max(lumLD, lumLC) + 0.05f);
    float hfDiff = fabs((lumC - lumLC) - (lumD - lumLD));

    float bulbGeneral = smoothstepF(0.08f, 0.30f, relFlicker) * smoothstepF(0.05f, 0.18f, hfDiff);
    float bulbOff = smoothstepF(0.08f, 0.22f, lumD - lumC)
                  * smoothstepF(0.28f, 0.08f, lumC)
                  * smoothstepF(0.012f, 0.065f, lumLD - lumLC);
    float bulbOn  = smoothstepF(0.10f, 0.26f, lumC - lumD)
                  * smoothstepF(0.45f, 0.85f, lumC)
                  * smoothstepF(0.012f, 0.065f, lumLC - lumLD);
    float bulbMask = clamp(max(bulbGeneral, max(bulbOff, bulbOn)), 0.0f, 1.0f);

    float steadyArea = smoothstepF(0.035f, 0.008f, relFlicker)
                     * smoothstepF(0.12f, 0.03f, fabs(lumC - lumD));
    float effSharp = mix(keepSharpness, 1.0f, steadyArea * min(keepSharpness * 2.0f, 1.0f));
    float detailW = effSharp * (1.0f - bulbMask);

    float3 deflickFinal = mix(dRGB, cSharp, detailW);
    float3 outRGB = mix(cRGB, deflickFinal, strength);

    dstImg[dIdx + 0] = outRGB.x;
    dstImg[dIdx + 1] = outRGB.y;
    dstImg[dIdx + 2] = outRGB.z;
    dstImg[dIdx + 3] = cA;
}

__kernel void CopyBypassKernel(
    int width,
    int height,
    int srcRowFloats,
    int dstRowFloats,
    __global const float* src,
    __global float* dst)
{
    int x = (int)get_global_id(0);
    int y = (int)get_global_id(1);
    if (x >= width || y >= height) return;
    int s = y * srcRowFloats + x * 4;
    int d = y * dstRowFloats + x * 4;
    dst[d + 0] = src[s + 0];
    dst[d + 1] = src[s + 1];
    dst[d + 2] = src[s + 2];
    dst[d + 3] = src[s + 3];
}
)OPENCL";

struct ProgramKey {
    void* ctx = nullptr;
    void* dev = nullptr;
    bool operator==(const ProgramKey& o) const { return ctx == o.ctx && dev == o.dev; }
};

struct ProgramKeyHash {
    size_t operator()(const ProgramKey& k) const {
        return std::hash<void*>()(k.ctx) ^ (std::hash<void*>()(k.dev) << 1);
    }
};

std::mutex gClProgMutex;
std::unordered_map<ProgramKey, cl_program, ProgramKeyHash> gClPrograms;

cl_program getOrBuildProgram(const OpenCLApi* api, cl_context ctx, cl_device_id dev) {
    std::lock_guard<std::mutex> lock(gClProgMutex);
    ProgramKey key{ctx, dev};
    auto it = gClPrograms.find(key);
    if (it != gClPrograms.end()) {
        return it->second;
    }

    cl_int err = CL_SUCCESS;
    const char* src = kOpenCLKernelSource;
    cl_program prog = api->createProgramWithSource(ctx, 1, &src, nullptr, &err);
    if (!prog || err != CL_SUCCESS) {
        std::fprintf(stderr, "SimpleDeflicker OpenCL createProgram failed (%d)\n", err);
        return nullptr;
    }

    err = api->buildProgram(prog, 1, &dev, "-cl-fast-relaxed-math", nullptr, nullptr);
    if (err != CL_SUCCESS) {
        size_t logSize = 0;
        api->getProgramBuildInfo(prog, dev, CL_PROGRAM_BUILD_LOG, 0, nullptr, &logSize);
        if (logSize > 1) {
            std::vector<char> log(logSize, '\0');
            api->getProgramBuildInfo(prog, dev, CL_PROGRAM_BUILD_LOG, logSize, log.data(), nullptr);
            std::fprintf(stderr, "SimpleDeflicker OpenCL build error (%d): %s\n", err, log.data());
        }
        api->releaseProgram(prog);
        return nullptr;
    }

    gClPrograms[key] = prog;
    return prog;
}

inline size_t roundUp(size_t val, size_t mult) {
    return ((val + mult - 1) / mult) * mult;
}

} // namespace

bool isOpenCLAvailable() {
    return loadOpenCLApi() != nullptr;
}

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
) {
    if (!clCmdQueue || !dst.clMem || !curr.clMem || curr.width <= 0 || curr.height <= 0) {
        return false;
    }

    const OpenCLApi* api = loadOpenCLApi();
    if (!api) return false;

    cl_command_queue cmdQ = static_cast<cl_command_queue>(clCmdQueue);
    cl_context ctx = nullptr;
    cl_device_id dev = nullptr;
    if (api->getCommandQueueInfo(cmdQ, CL_QUEUE_CONTEXT, sizeof(ctx), &ctx, nullptr) != CL_SUCCESS || !ctx) {
        return false;
    }
    if (api->getCommandQueueInfo(cmdQ, CL_QUEUE_DEVICE, sizeof(dev), &dev, nullptr) != CL_SUCCESS || !dev) {
        return false;
    }

    cl_program prog = getOrBuildProgram(api, ctx, dev);
    if (!prog) return false;

    cl_mem currBuf = static_cast<cl_mem>(curr.clMem);
    cl_mem dstBuf = static_cast<cl_mem>(dst.clMem);
    const bool hasM1 = prev1 && prev1->clMem && prev1->width == curr.width && prev1->height == curr.height;
    const bool hasP1 = next1 && next1->clMem && next1->width == curr.width && next1->height == curr.height;
    const bool wantHeavy = (params.mode == FlickerMode::Heavy);
    const bool hasM2 = wantHeavy && hasM1 && prev2 && prev2->clMem && prev2->width == curr.width && prev2->height == curr.height;
    const bool hasP2 = wantHeavy && hasP1 && next2 && next2->clMem && next2->width == curr.width && next2->height == curr.height;

    const size_t localSize[2] = {16, 16};

    if (params.strength <= 1e-5f || (!hasM1 && !hasP1)) {
        cl_int err = CL_SUCCESS;
        cl_kernel kBypass = api->createKernel(prog, "CopyBypassKernel", &err);
        if (!kBypass || err != CL_SUCCESS) return false;

        int w = curr.width, h = curr.height, sr = curr.rowFloats, dr = dst.rowFloats;
        err  = api->setKernelArg(kBypass, 0, sizeof(int), &w);
        err |= api->setKernelArg(kBypass, 1, sizeof(int), &h);
        err |= api->setKernelArg(kBypass, 2, sizeof(int), &sr);
        err |= api->setKernelArg(kBypass, 3, sizeof(int), &dr);
        err |= api->setKernelArg(kBypass, 4, sizeof(cl_mem), &currBuf);
        err |= api->setKernelArg(kBypass, 5, sizeof(cl_mem), &dstBuf);

        const size_t globalSize[2] = {roundUp(static_cast<size_t>(w), 16), roundUp(static_cast<size_t>(h), 16)};
        if (err == CL_SUCCESS) {
            err = api->enqueueNDRangeKernel(cmdQ, kBypass, 2, nullptr, globalSize, localSize, 0, nullptr, nullptr);
        }
        api->releaseKernel(kBypass);
        return err == CL_SUCCESS;
    }

    int flowW = 0, flowH = 0;
    computeFlowDims(curr.width, curr.height, params.flow_width, flowW, flowH);
    const size_t fPixels = static_cast<size_t>(flowW) * static_cast<size_t>(flowH);
    const size_t lumaBytes = fPixels * sizeof(float);

    cl_int err = CL_SUCCESS;
    cl_mem lumaCurrDev = api->createBuffer(ctx, CL_MEM_WRITE_ONLY, lumaBytes, nullptr, &err);
    cl_mem lumaM1Dev = (hasM1 && err == CL_SUCCESS) ? api->createBuffer(ctx, CL_MEM_WRITE_ONLY, lumaBytes, nullptr, &err) : nullptr;
    cl_mem lumaP1Dev = (hasP1 && err == CL_SUCCESS) ? api->createBuffer(ctx, CL_MEM_WRITE_ONLY, lumaBytes, nullptr, &err) : nullptr;
    cl_mem lumaM2Dev = (hasM2 && err == CL_SUCCESS) ? api->createBuffer(ctx, CL_MEM_WRITE_ONLY, lumaBytes, nullptr, &err) : nullptr;
    cl_mem lumaP2Dev = (hasP2 && err == CL_SUCCESS) ? api->createBuffer(ctx, CL_MEM_WRITE_ONLY, lumaBytes, nullptr, &err) : nullptr;

    auto releaseLumaDev = [&]() {
        if (lumaCurrDev) api->releaseMemObject(lumaCurrDev);
        if (lumaM1Dev) api->releaseMemObject(lumaM1Dev);
        if (lumaP1Dev) api->releaseMemObject(lumaP1Dev);
        if (lumaM2Dev) api->releaseMemObject(lumaM2Dev);
        if (lumaP2Dev) api->releaseMemObject(lumaP2Dev);
    };

    if (err != CL_SUCCESS || !lumaCurrDev) {
        releaseLumaDev();
        return false;
    }

    // Step 1: Anti-aliased 4x4 GPU downsample into tiny 640x480 float luma mats
    cl_kernel kDS = api->createKernel(prog, "DownsampleLumaKernel", &err);
    if (!kDS || err != CL_SUCCESS) {
        releaseLumaDev();
        return false;
    }

    const size_t dsGlobal[2] = {roundUp(static_cast<size_t>(flowW), 16), roundUp(static_cast<size_t>(flowH), 16)};
    auto enqueueDS = [&](const OpenCLBufferDesc& src, cl_mem outDev, cl_event* outEv) -> bool {
        cl_mem srcMem = static_cast<cl_mem>(src.clMem);
        int sw = src.width, sh = src.height, srf = src.rowFloats;
        cl_int e = CL_SUCCESS;
        e  = api->setKernelArg(kDS, 0, sizeof(int), &sw);
        e |= api->setKernelArg(kDS, 1, sizeof(int), &sh);
        e |= api->setKernelArg(kDS, 2, sizeof(int), &srf);
        e |= api->setKernelArg(kDS, 3, sizeof(int), &flowW);
        e |= api->setKernelArg(kDS, 4, sizeof(int), &flowH);
        e |= api->setKernelArg(kDS, 5, sizeof(cl_mem), &srcMem);
        e |= api->setKernelArg(kDS, 6, sizeof(cl_mem), &outDev);
        if (e != CL_SUCCESS) return false;
        return api->enqueueNDRangeKernel(cmdQ, kDS, 2, nullptr, dsGlobal, localSize, 0, nullptr, outEv) == CL_SUCCESS;
    };

    struct LumaReadJob {
        cl_mem devBuf;
        void* hostPtr;
        cl_event dsEv;
    };
    LumaWindow lWin;
    lWin.curr.create(flowH, flowW, CV_32FC1);
    if (hasM1) lWin.prev1.create(flowH, flowW, CV_32FC1);
    if (hasP1) lWin.next1.create(flowH, flowW, CV_32FC1);
    if (hasM2) lWin.prev2.create(flowH, flowW, CV_32FC1);
    if (hasP2) lWin.next2.create(flowH, flowW, CV_32FC1);

    std::vector<LumaReadJob> jobs;
    jobs.reserve(5);

    auto addJob = [&](const OpenCLBufferDesc& src, cl_mem devBuf, void* hostPtr) -> bool {
        cl_event ev = nullptr;
        if (!enqueueDS(src, devBuf, &ev)) return false;
        jobs.push_back({devBuf, hostPtr, ev});
        return true;
    };

    bool okDS = addJob(curr, lumaCurrDev, lWin.curr.data);
    if (okDS && hasM1) okDS = addJob(*prev1, lumaM1Dev, lWin.prev1.data);
    if (okDS && hasP1) okDS = addJob(*next1, lumaP1Dev, lWin.next1.data);
    if (okDS && hasM2) okDS = addJob(*prev2, lumaM2Dev, lWin.prev2.data);
    if (okDS && hasP2) okDS = addJob(*next2, lumaP2Dev, lWin.next2.data);
    api->releaseKernel(kDS);

    cl_int rErr = okDS ? CL_SUCCESS : -1;
    for (size_t i = 0; i < jobs.size(); ++i) {
        if (rErr == CL_SUCCESS) {
            const cl_bool blocking = (i + 1 == jobs.size()) ? CL_TRUE : CL_FALSE;
            const cl_uint nWait = jobs[i].dsEv ? 1 : 0;
            rErr |= api->enqueueReadBuffer(
                cmdQ, jobs[i].devBuf, blocking, 0, lumaBytes, jobs[i].hostPtr,
                nWait, jobs[i].dsEv ? &jobs[i].dsEv : nullptr, nullptr
            );
        }
        if (jobs[i].dsEv) api->releaseEvent(jobs[i].dsEv);
    }
    releaseLumaDev();

    if (rErr != CL_SUCCESS) return false;

    // Step 2: Cached Hybrid Fine + Half-Coarse DIS optical flow (+ fast composition in Heavy mode)
    ComputedFlowMaps fm = computeFlowMapsFromLuma(lWin, curr.width, curr.height, params, cache);

    // Step 3: Upload tiny flow+weight maps & run bicubic GPU warp/blend + detail restore
    const size_t fwBytes = fPixels * sizeof(float) * 4;
    float dummyZero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    auto makeFwBuf = [&](bool present, const cv::Mat& mat) -> cl_mem {
        if (err != CL_SUCCESS) return nullptr;
        if (present && !mat.empty()) {
            return api->createBuffer(ctx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, fwBytes, const_cast<uchar*>(mat.data), &err);
        }
        return api->createBuffer(ctx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, sizeof(dummyZero), dummyZero, &err);
    };

    cl_mem m1FwDev = makeFwBuf(fm.has_m1, fm.m1_fw);
    cl_mem p1FwDev = makeFwBuf(fm.has_p1, fm.p1_fw);
    cl_mem m2FwDev = makeFwBuf(fm.has_m2, fm.m2_fw);
    cl_mem p2FwDev = makeFwBuf(fm.has_p2, fm.p2_fw);

    auto releaseFwDevs = [&]() {
        if (m1FwDev) api->releaseMemObject(m1FwDev);
        if (p1FwDev) api->releaseMemObject(p1FwDev);
        if (m2FwDev) api->releaseMemObject(m2FwDev);
        if (p2FwDev) api->releaseMemObject(p2FwDev);
    };

    if (err != CL_SUCCESS || !m1FwDev || !p1FwDev || !m2FwDev || !p2FwDev) {
        releaseFwDevs();
        return false;
    }

    cl_kernel kBlend = api->createKernel(prog, "MotionCompBlendKernel", &err);
    if (!kBlend || err != CL_SUCCESS) {
        releaseFwDevs();
        return false;
    }

    const float strength = std::clamp(params.strength, 0.0f, 1.0f);
    const float keepSharp = std::clamp(params.keep_sharpness, 0.0f, 1.0f);
    const bool doDetailRestore = (keepSharp > 1e-4f);

    int w = curr.width;
    int h = curr.height;
    int drf = dst.rowFloats;
    int crf = curr.rowFloats;
    int m1rf = hasM1 ? prev1->rowFloats : curr.rowFloats;
    int p1rf = hasP1 ? next1->rowFloats : curr.rowFloats;
    int m2rf = hasM2 ? prev2->rowFloats : curr.rowFloats;
    int p2rf = hasP2 ? next2->rowFloats : curr.rowFloats;
    int iHasM1 = fm.has_m1 ? 1 : 0;
    int iHasP1 = fm.has_p1 ? 1 : 0;
    int iHasM2 = fm.has_m2 ? 1 : 0;
    int iHasP2 = fm.has_p2 ? 1 : 0;
    int iApplyDirect = doDetailRestore ? 0 : 1;
    float dzSq = params.deadzone_px * params.deadzone_px;
    cl_mem m1Img = hasM1 ? static_cast<cl_mem>(prev1->clMem) : currBuf;
    cl_mem p1Img = hasP1 ? static_cast<cl_mem>(next1->clMem) : currBuf;
    cl_mem m2Img = hasM2 ? static_cast<cl_mem>(prev2->clMem) : currBuf;
    cl_mem p2Img = hasP2 ? static_cast<cl_mem>(next2->clMem) : currBuf;

    err  = api->setKernelArg(kBlend,  0, sizeof(int), &w);
    err |= api->setKernelArg(kBlend,  1, sizeof(int), &h);
    err |= api->setKernelArg(kBlend,  2, sizeof(int), &drf);
    err |= api->setKernelArg(kBlend,  3, sizeof(int), &crf);
    err |= api->setKernelArg(kBlend,  4, sizeof(int), &m1rf);
    err |= api->setKernelArg(kBlend,  5, sizeof(int), &p1rf);
    err |= api->setKernelArg(kBlend,  6, sizeof(int), &m2rf);
    err |= api->setKernelArg(kBlend,  7, sizeof(int), &p2rf);
    err |= api->setKernelArg(kBlend,  8, sizeof(int), &flowW);
    err |= api->setKernelArg(kBlend,  9, sizeof(int), &flowH);
    err |= api->setKernelArg(kBlend, 10, sizeof(int), &iHasM1);
    err |= api->setKernelArg(kBlend, 11, sizeof(int), &iHasP1);
    err |= api->setKernelArg(kBlend, 12, sizeof(int), &iHasM2);
    err |= api->setKernelArg(kBlend, 13, sizeof(int), &iHasP2);
    err |= api->setKernelArg(kBlend, 14, sizeof(int), &iApplyDirect);
    err |= api->setKernelArg(kBlend, 15, sizeof(float), &strength);
    err |= api->setKernelArg(kBlend, 16, sizeof(float), &dzSq);
    err |= api->setKernelArg(kBlend, 17, sizeof(cl_mem), &currBuf);
    err |= api->setKernelArg(kBlend, 18, sizeof(cl_mem), &m1Img);
    err |= api->setKernelArg(kBlend, 19, sizeof(cl_mem), &p1Img);
    err |= api->setKernelArg(kBlend, 20, sizeof(cl_mem), &m2Img);
    err |= api->setKernelArg(kBlend, 21, sizeof(cl_mem), &p2Img);
    err |= api->setKernelArg(kBlend, 22, sizeof(cl_mem), &m1FwDev);
    err |= api->setKernelArg(kBlend, 23, sizeof(cl_mem), &p1FwDev);
    err |= api->setKernelArg(kBlend, 24, sizeof(cl_mem), &m2FwDev);
    err |= api->setKernelArg(kBlend, 25, sizeof(cl_mem), &p2FwDev);
    err |= api->setKernelArg(kBlend, 26, sizeof(cl_mem), &dstBuf);

    const size_t fullGlobal[2] = {roundUp(static_cast<size_t>(w), 16), roundUp(static_cast<size_t>(h), 16)};
    cl_event evBlend = nullptr;
    if (err == CL_SUCCESS) {
        err = api->enqueueNDRangeKernel(
            cmdQ, kBlend, 2, nullptr, fullGlobal, localSize,
            0, nullptr, doDetailRestore ? &evBlend : nullptr
        );
    }

    api->releaseKernel(kBlend);
    releaseFwDevs();

    if (err != CL_SUCCESS || !doDetailRestore) {
        if (evBlend) api->releaseEvent(evBlend);
        return err == CL_SUCCESS;
    }

    // Step 4: Low-res separable illumination blur + detail-preserving sharpness restore in-place on dstBuf
    int lowW = 0, lowH = 0;
    computeLowFreqDims(w, h, lowW, lowH);
    const size_t lowBytes = static_cast<size_t>(lowW) * static_cast<size_t>(lowH) * sizeof(float) * 4;
    const size_t lowGlobal[2] = {roundUp(static_cast<size_t>(lowW), 16), roundUp(static_cast<size_t>(lowH), 16)};

    cl_mem lowC = api->createBuffer(ctx, CL_MEM_READ_WRITE, lowBytes, nullptr, &err);
    cl_mem lowD = (err == CL_SUCCESS) ? api->createBuffer(ctx, CL_MEM_READ_WRITE, lowBytes, nullptr, &err) : nullptr;
    cl_mem tmpC = (err == CL_SUCCESS) ? api->createBuffer(ctx, CL_MEM_READ_WRITE, lowBytes, nullptr, &err) : nullptr;
    cl_mem tmpD = (err == CL_SUCCESS) ? api->createBuffer(ctx, CL_MEM_READ_WRITE, lowBytes, nullptr, &err) : nullptr;

    cl_kernel kLowDS = (err == CL_SUCCESS) ? api->createKernel(prog, "DownsampleLowFreqPairKernel", &err) : nullptr;
    cl_kernel kBlurH = (err == CL_SUCCESS) ? api->createKernel(prog, "BlurLowFreqHKernel", &err) : nullptr;
    cl_kernel kBlurV = (err == CL_SUCCESS) ? api->createKernel(prog, "BlurLowFreqVKernel", &err) : nullptr;
    cl_kernel kDetail = (err == CL_SUCCESS) ? api->createKernel(prog, "DetailRestoreKernel", &err) : nullptr;

    cl_event evLowDS = nullptr;
    cl_event evBlurH = nullptr;
    cl_event evBlurV = nullptr;

    if (err == CL_SUCCESS && lowC && lowD && tmpC && tmpD && kLowDS && kBlurH && kBlurV && kDetail) {
        // 4a: Downsample curr & deflick -> lowC, lowD
        err  = api->setKernelArg(kLowDS, 0, sizeof(int), &w);
        err |= api->setKernelArg(kLowDS, 1, sizeof(int), &h);
        err |= api->setKernelArg(kLowDS, 2, sizeof(int), &crf);
        err |= api->setKernelArg(kLowDS, 3, sizeof(int), &drf);
        err |= api->setKernelArg(kLowDS, 4, sizeof(int), &lowW);
        err |= api->setKernelArg(kLowDS, 5, sizeof(int), &lowH);
        err |= api->setKernelArg(kLowDS, 6, sizeof(cl_mem), &currBuf);
        err |= api->setKernelArg(kLowDS, 7, sizeof(cl_mem), &dstBuf);
        err |= api->setKernelArg(kLowDS, 8, sizeof(cl_mem), &lowC);
        err |= api->setKernelArg(kLowDS, 9, sizeof(cl_mem), &lowD);
        if (err == CL_SUCCESS) {
            err = api->enqueueNDRangeKernel(
                cmdQ, kLowDS, 2, nullptr, lowGlobal, localSize,
                evBlend ? 1 : 0, evBlend ? &evBlend : nullptr, &evLowDS
            );
        }

        // 4b: BlurH (lowC/lowD -> tmpC/tmpD)
        if (err == CL_SUCCESS) {
            err  = api->setKernelArg(kBlurH, 0, sizeof(int), &lowW);
            err |= api->setKernelArg(kBlurH, 1, sizeof(int), &lowH);
            err |= api->setKernelArg(kBlurH, 2, sizeof(cl_mem), &lowC);
            err |= api->setKernelArg(kBlurH, 3, sizeof(cl_mem), &lowD);
            err |= api->setKernelArg(kBlurH, 4, sizeof(cl_mem), &tmpC);
            err |= api->setKernelArg(kBlurH, 5, sizeof(cl_mem), &tmpD);
            if (err == CL_SUCCESS) {
                err = api->enqueueNDRangeKernel(
                    cmdQ, kBlurH, 2, nullptr, lowGlobal, localSize,
                    evLowDS ? 1 : 0, evLowDS ? &evLowDS : nullptr, &evBlurH
                );
            }
        }

        // 4c: BlurV (tmpC/tmpD -> lowC/lowD)
        if (err == CL_SUCCESS) {
            err  = api->setKernelArg(kBlurV, 0, sizeof(int), &lowW);
            err |= api->setKernelArg(kBlurV, 1, sizeof(int), &lowH);
            err |= api->setKernelArg(kBlurV, 2, sizeof(cl_mem), &tmpC);
            err |= api->setKernelArg(kBlurV, 3, sizeof(cl_mem), &tmpD);
            err |= api->setKernelArg(kBlurV, 4, sizeof(cl_mem), &lowC);
            err |= api->setKernelArg(kBlurV, 5, sizeof(cl_mem), &lowD);
            if (err == CL_SUCCESS) {
                err = api->enqueueNDRangeKernel(
                    cmdQ, kBlurV, 2, nullptr, lowGlobal, localSize,
                    evBlurH ? 1 : 0, evBlurH ? &evBlurH : nullptr, &evBlurV
                );
            }
        }

        // 4d: DetailRestore in-place on dstBuf
        if (err == CL_SUCCESS) {
            err  = api->setKernelArg(kDetail,  0, sizeof(int), &w);
            err |= api->setKernelArg(kDetail,  1, sizeof(int), &h);
            err |= api->setKernelArg(kDetail,  2, sizeof(int), &crf);
            err |= api->setKernelArg(kDetail,  3, sizeof(int), &drf);
            err |= api->setKernelArg(kDetail,  4, sizeof(int), &lowW);
            err |= api->setKernelArg(kDetail,  5, sizeof(int), &lowH);
            err |= api->setKernelArg(kDetail,  6, sizeof(float), &strength);
            err |= api->setKernelArg(kDetail,  7, sizeof(float), &keepSharp);
            err |= api->setKernelArg(kDetail,  8, sizeof(cl_mem), &currBuf);
            err |= api->setKernelArg(kDetail,  9, sizeof(cl_mem), &lowC);
            err |= api->setKernelArg(kDetail, 10, sizeof(cl_mem), &lowD);
            err |= api->setKernelArg(kDetail, 11, sizeof(cl_mem), &dstBuf);
            if (err == CL_SUCCESS) {
                err = api->enqueueNDRangeKernel(
                    cmdQ, kDetail, 2, nullptr, fullGlobal, localSize,
                    evBlurV ? 1 : 0, evBlurV ? &evBlurV : nullptr, nullptr
                );
            }
        }
    }

    if (evBlend) api->releaseEvent(evBlend);
    if (evLowDS) api->releaseEvent(evLowDS);
    if (evBlurH) api->releaseEvent(evBlurH);
    if (evBlurV) api->releaseEvent(evBlurV);
    if (kLowDS) api->releaseKernel(kLowDS);
    if (kBlurH) api->releaseKernel(kBlurH);
    if (kBlurV) api->releaseKernel(kBlurV);
    if (kDetail) api->releaseKernel(kDetail);
    if (lowC) api->releaseMemObject(lowC);
    if (lowD) api->releaseMemObject(lowD);
    if (tmpC) api->releaseMemObject(tmpC);
    if (tmpD) api->releaseMemObject(tmpD);

    return err == CL_SUCCESS;
}

} // namespace hybrid_deflicker
