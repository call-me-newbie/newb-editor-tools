#include "outline_opencl.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

#if defined(_WIN32) || defined(_WIN64)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #define OUTLINE_CL_CALL __stdcall
#else
  #include <dlfcn.h>
  #define OUTLINE_CL_CALL
#endif

namespace simple_outline {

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
constexpr cl_bool CL_TRUE = 1;
constexpr cl_command_queue_info CL_QUEUE_CONTEXT = 0x1090;
constexpr cl_command_queue_info CL_QUEUE_DEVICE = 0x1091;
constexpr cl_mem_flags CL_MEM_WRITE_ONLY = (1ULL << 1);
constexpr cl_mem_flags CL_MEM_READ_ONLY = (1ULL << 2);

using pfn_clGetCommandQueueInfo = cl_int(OUTLINE_CL_CALL*)(
    cl_command_queue, cl_command_queue_info, size_t, void*, size_t*);
using pfn_clCreateBuffer = cl_mem(OUTLINE_CL_CALL*)(
    cl_context, cl_mem_flags, size_t, void*, cl_int*);
using pfn_clReleaseMemObject = cl_int(OUTLINE_CL_CALL*)(cl_mem);
using pfn_clCreateProgramWithSource = cl_program(OUTLINE_CL_CALL*)(
    cl_context, cl_uint, const char**, const size_t*, cl_int*);
using pfn_clBuildProgram = cl_int(OUTLINE_CL_CALL*)(
    cl_program, cl_uint, const cl_device_id*, const char*,
    void(OUTLINE_CL_CALL*)(cl_program, void*), void*);
using pfn_clReleaseProgram = cl_int(OUTLINE_CL_CALL*)(cl_program);
using pfn_clCreateKernel = cl_kernel(OUTLINE_CL_CALL*)(
    cl_program, const char*, cl_int*);
using pfn_clReleaseKernel = cl_int(OUTLINE_CL_CALL*)(cl_kernel);
using pfn_clSetKernelArg = cl_int(OUTLINE_CL_CALL*)(
    cl_kernel, cl_uint, size_t, const void*);
using pfn_clEnqueueNDRangeKernel = cl_int(OUTLINE_CL_CALL*)(
    cl_command_queue, cl_kernel, cl_uint, const size_t*, const size_t*,
    const size_t*, cl_uint, const cl_event*, cl_event*);
using pfn_clEnqueueReadBuffer = cl_int(OUTLINE_CL_CALL*)(
    cl_command_queue, cl_mem, cl_bool, size_t, size_t, void*,
    cl_uint, const cl_event*, cl_event*);
using pfn_clEnqueueWriteBuffer = cl_int(OUTLINE_CL_CALL*)(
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
    pfn_clReleaseKernel releaseKernel = nullptr;
    pfn_clSetKernelArg setKernelArg = nullptr;
    pfn_clEnqueueNDRangeKernel enqueueNDRangeKernel = nullptr;
    pfn_clEnqueueReadBuffer enqueueReadBuffer = nullptr;
    pfn_clEnqueueWriteBuffer enqueueWriteBuffer = nullptr;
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
    gClApi.releaseKernel = reinterpret_cast<pfn_clReleaseKernel>(loadSym("clReleaseKernel"));
    gClApi.setKernelArg = reinterpret_cast<pfn_clSetKernelArg>(loadSym("clSetKernelArg"));
    gClApi.enqueueNDRangeKernel = reinterpret_cast<pfn_clEnqueueNDRangeKernel>(loadSym("clEnqueueNDRangeKernel"));
    gClApi.enqueueReadBuffer = reinterpret_cast<pfn_clEnqueueReadBuffer>(loadSym("clEnqueueReadBuffer"));
    gClApi.enqueueWriteBuffer = reinterpret_cast<pfn_clEnqueueWriteBuffer>(loadSym("clEnqueueWriteBuffer"));

    gClApi.loaded =
        gClApi.getCommandQueueInfo && gClApi.createBuffer && gClApi.releaseMemObject &&
        gClApi.createProgramWithSource && gClApi.buildProgram && gClApi.releaseProgram &&
        gClApi.createKernel && gClApi.releaseKernel && gClApi.setKernelArg &&
        gClApi.enqueueNDRangeKernel && gClApi.enqueueReadBuffer && gClApi.enqueueWriteBuffer;

    return gClApi.loaded ? &gClApi : nullptr;
}

static const char* kOutlineOpenCLSrc = R"(
__kernel void SampleHashKernel(
    __global const float* src,
    __global uint* outSamples,
    int width,
    int height,
    int rowFloats,
    int stepX,
    int stepY,
    int gridW,
    int gridH)
{
    int gx = (int)get_global_id(0);
    int gy = (int)get_global_id(1);
    if (gx >= gridW || gy >= gridH) return;
    int tx = gx * stepX;
    int ty = gy * stepY;
    if (tx >= width || ty >= height) {
        outSamples[gy * gridW + gx] = 0u;
        return;
    }
    int fy = height - 1 - ty;
    int idx = fy * rowFloats + tx * 4;
    uint r = (uint)(clamp(src[idx + 0], 0.0f, 1.0f) * 255.0f);
    uint g = (uint)(clamp(src[idx + 1], 0.0f, 1.0f) * 255.0f);
    uint b = (uint)(clamp(src[idx + 2], 0.0f, 1.0f) * 255.0f);
    uint a = (uint)(clamp(src[idx + 3], 0.0f, 1.0f) * 255.0f);
    outSamples[gy * gridW + gx] = r | (g << 8) | (b << 16) | (a << 24);
}

__kernel void CompositeOutlineKernel(
    __global float* dst,
    __global const uchar4* fgRgba8,
    __global const short* groupMap,
    __global const uchar4* strokeRgba8,
    __global const float* groupFill,
    __global const uchar* shadowU8,
    int width,
    int height,
    int dstRowFloats,
    int roiX,
    int roiY,
    int roiW,
    int roiH,
    int numGroups,
    int hasStrokes,
    int hasShadow,
    float globalFill)
{
    int x = (int)get_global_id(0);
    int y = (int)get_global_id(1);
    if (x >= width || y >= height) return;

    int ty = height - 1 - y;
    int dstIdx = y * dstRowFloats + x * 4;

    if (x < roiX || x >= roiX + roiW || ty < roiY || ty >= roiY + roiH) {
        dst[dstIdx + 0] = 0.0f;
        dst[dstIdx + 1] = 0.0f;
        dst[dstIdx + 2] = 0.0f;
        dst[dstIdx + 3] = 0.0f;
        return;
    }

    int rx = x - roiX;
    int ry = ty - roiY;
    int rIdx = ry * roiW + rx;

    uchar4 fg = fgRgba8[rIdx];
    float fa = (float)fg.w * (1.0f / 255.0f);
    float fillFactor = 0.0f;
    if (globalFill >= 0.0f) {
        fillFactor = globalFill;
    } else {
        int g = (int)groupMap[rIdx];
        if (g >= 0 && g < numGroups) {
            fillFactor = groupFill[g];
        }
    }

    float effA = fa * fillFactor;
    float shA = (hasShadow != 0) ? ((float)shadowU8[rIdx] * (1.0f / 255.0f)) : 0.0f;
    float fr = ((float)fg.x * (1.0f / 255.0f)) * effA;
    float fg_c = ((float)fg.y * (1.0f / 255.0f)) * effA;
    float fb = ((float)fg.z * (1.0f / 255.0f)) * effA;
    float baseA = clamp(effA + shA * (1.0f - effA), 0.0f, 1.0f);

    if (hasStrokes != 0) {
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

__kernel void ClearOutputKernel(
    __global float* dst,
    int width,
    int height,
    int rowFloats)
{
    int x = (int)get_global_id(0);
    int y = (int)get_global_id(1);
    if (x >= width || y >= height) return;
    int idx = y * rowFloats + x * 4;
    dst[idx + 0] = 0.0f;
    dst[idx + 1] = 0.0f;
    dst[idx + 2] = 0.0f;
    dst[idx + 3] = 0.0f;
}
)";

struct CLContextState {
    cl_context ctx = nullptr;
    cl_device_id dev = nullptr;
    cl_program prog = nullptr;
    cl_kernel hashK = nullptr;
    cl_kernel compK = nullptr;
    cl_kernel clearK = nullptr;

    cl_mem hashBuf = nullptr;
    size_t hashBufCap = 0;

    uint64_t cachedHash = 0;
    int cachedW = 0;
    int cachedH = 0;
    RemoveBgMode cachedRemoveBg = RemoveBgMode::Off;
    cl_mem fgRgba8Buf = nullptr;
    size_t fgCap = 0;
    cl_mem groupMapBuf = nullptr;
    size_t gmCap = 0;

    cl_mem strokeRgba8Buf = nullptr;
    size_t strokeCap = 0;
    cl_mem shadowU8Buf = nullptr;
    size_t shadowCap = 0;
    cl_mem groupFillBuf = nullptr;
    size_t gfCap = 0;

    std::vector<uint32_t> hostHashSamples;
    std::vector<float> hostReadback;
    std::vector<uint8_t> hostFgRgba8;
    cv::Mat hostStrokeMat;
    cv::Mat hostShadowMat;

    bool ensureBuf(const OpenCLApi* api, cl_mem& buf, size_t& cap, size_t need, cl_mem_flags flags) {
        size_t req = std::max<size_t>(256, need);
        if (!buf || cap < req) {
            if (buf) api->releaseMemObject(buf);
            cl_int err = CL_SUCCESS;
            buf = api->createBuffer(ctx, flags, req, nullptr, &err);
            if (!buf || err != CL_SUCCESS) {
                buf = nullptr;
                cap = 0;
                return false;
            }
            cap = req;
        }
        return true;
    }
};

std::mutex gClStateMutex;
std::unordered_map<cl_context, CLContextState> gClStates;

CLContextState* getOrInitState(const OpenCLApi* api, cl_command_queue queue) {
    cl_context ctx = nullptr;
    cl_device_id dev = nullptr;
    if (api->getCommandQueueInfo(queue, CL_QUEUE_CONTEXT, sizeof(ctx), &ctx, nullptr) != CL_SUCCESS || !ctx) {
        return nullptr;
    }
    if (api->getCommandQueueInfo(queue, CL_QUEUE_DEVICE, sizeof(dev), &dev, nullptr) != CL_SUCCESS || !dev) {
        return nullptr;
    }

    auto& st = gClStates[ctx];
    if (st.prog && st.hashK && st.compK && st.clearK) {
        return &st;
    }

    st.ctx = ctx;
    st.dev = dev;
    cl_int err = CL_SUCCESS;
    const char* srcPtr = kOutlineOpenCLSrc;
    const size_t srcLen = std::strlen(kOutlineOpenCLSrc);
    st.prog = api->createProgramWithSource(ctx, 1, &srcPtr, &srcLen, &err);
    if (!st.prog || err != CL_SUCCESS) {
        st.prog = nullptr;
        return nullptr;
    }
    if (api->buildProgram(st.prog, 1, &dev, "-cl-fast-relaxed-math", nullptr, nullptr) != CL_SUCCESS) {
        api->releaseProgram(st.prog);
        st.prog = nullptr;
        return nullptr;
    }
    st.hashK = api->createKernel(st.prog, "SampleHashKernel", &err);
    st.compK = api->createKernel(st.prog, "CompositeOutlineKernel", &err);
    st.clearK = api->createKernel(st.prog, "ClearOutputKernel", &err);
    if (!st.hashK || !st.compK || !st.clearK) {
        return nullptr;
    }
    return &st;
}

inline uint64_t fnv1aMix(uint64_t h, uint64_t v) {
    h ^= v;
    h *= 1099511628211ULL;
    return h;
}

inline size_t roundUp(size_t n, size_t m) {
    return ((n + m - 1) / m) * m;
}

} // namespace

bool isOpenCLAvailable() {
    return loadOpenCLApi() != nullptr;
}

bool runOpenCLOutlineAndFill(
    void* clCmdQueue,
    const OpenCLBufferDesc& dst,
    const OpenCLBufferDesc& src,
    const OutlineParams& params,
    OutlineCache* cache
) {
    if (!clCmdQueue || !dst.clMem || !src.clMem || dst.width <= 0 || dst.height <= 0) {
        return false;
    }
    const OpenCLApi* api = loadOpenCLApi();
    if (!api) return false;

    std::lock_guard<std::mutex> lock(gClStateMutex);
    auto queue = reinterpret_cast<cl_command_queue>(clCmdQueue);
    auto dstMem = reinterpret_cast<cl_mem>(dst.clMem);
    auto srcMem = reinterpret_cast<cl_mem>(src.clMem);

    CLContextState* st = getOrInitState(api, queue);
    if (!st) return false;

    auto dispatchClear = [&]() -> bool {
        cl_int e = CL_SUCCESS;
        e |= api->setKernelArg(st->clearK, 0, sizeof(cl_mem), &dstMem);
        e |= api->setKernelArg(st->clearK, 1, sizeof(int), &dst.width);
        e |= api->setKernelArg(st->clearK, 2, sizeof(int), &dst.height);
        e |= api->setKernelArg(st->clearK, 3, sizeof(int), &dst.rowFloats);
        if (e != CL_SUCCESS) return false;
        size_t global[2] = {roundUp(dst.width, 16), roundUp(dst.height, 16)};
        size_t local[2] = {16, 16};
        return api->enqueueNDRangeKernel(queue, st->clearK, 2, nullptr, global, local, 0, nullptr, nullptr) == CL_SUCCESS;
    };

    const float p = std::clamp(params.progress, 0.0f, 1.0f);
    if (p <= 0.0005f) {
        return dispatchClear();
    }

    // 1) Compute 32x32 frame fingerprint directly on GPU
    const int stepX = std::max(1, src.width / 32);
    const int stepY = std::max(1, src.height / 32);
    const int gridW = (src.width + stepX - 1) / stepX;
    const int gridH = (src.height + stepY - 1) / stepY;
    const size_t nSamples = static_cast<size_t>(gridW) * gridH;

    if (!st->ensureBuf(api, st->hashBuf, st->hashBufCap, nSamples * sizeof(uint32_t), CL_MEM_WRITE_ONLY)) {
        return false;
    }

    {
        cl_int e = CL_SUCCESS;
        e |= api->setKernelArg(st->hashK, 0, sizeof(cl_mem), &srcMem);
        e |= api->setKernelArg(st->hashK, 1, sizeof(cl_mem), &st->hashBuf);
        e |= api->setKernelArg(st->hashK, 2, sizeof(int), &src.width);
        e |= api->setKernelArg(st->hashK, 3, sizeof(int), &src.height);
        e |= api->setKernelArg(st->hashK, 4, sizeof(int), &src.rowFloats);
        e |= api->setKernelArg(st->hashK, 5, sizeof(int), &stepX);
        e |= api->setKernelArg(st->hashK, 6, sizeof(int), &stepY);
        e |= api->setKernelArg(st->hashK, 7, sizeof(int), &gridW);
        e |= api->setKernelArg(st->hashK, 8, sizeof(int), &gridH);
        if (e != CL_SUCCESS) return false;
        size_t global[2] = {roundUp(gridW, 8), roundUp(gridH, 8)};
        size_t local[2] = {8, 8};
        if (api->enqueueNDRangeKernel(queue, st->hashK, 2, nullptr, global, local, 0, nullptr, nullptr) != CL_SUCCESS) {
            return false;
        }
        st->hostHashSamples.resize(nSamples);
        if (api->enqueueReadBuffer(
                queue, st->hashBuf, CL_TRUE, 0, nSamples * sizeof(uint32_t),
                st->hostHashSamples.data(), 0, nullptr, nullptr) != CL_SUCCESS) {
            return false;
        }
    }

    uint64_t h = 14695981039346656037ULL;
    h = fnv1aMix(h, static_cast<uint64_t>(src.width));
    h = fnv1aMix(h, static_cast<uint64_t>(src.height));
    for (uint32_t s : st->hostHashSamples) {
        h = fnv1aMix(h, static_cast<uint64_t>(s));
    }

    // 2) Check cached analysis (only read back full frame ONCE when image changes)
    std::shared_ptr<const CachedAnalysis> analysisPtr =
        cache ? cache->tryGet(h, src.width, src.height, params.remove_bg) : nullptr;

    if (!analysisPtr) {
        const size_t totalFloats = static_cast<size_t>(src.height) * src.rowFloats;
        st->hostReadback.resize(totalFloats);
        if (api->enqueueReadBuffer(
                queue, srcMem, CL_TRUE, 0, totalFloats * sizeof(float),
                st->hostReadback.data(), 0, nullptr, nullptr) != CL_SUCCESS) {
            return false;
        }
        cv::Mat topDown(src.height, src.width, CV_32FC4);
        const float* raw = st->hostReadback.data();
        for (int ty = 0; ty < src.height; ++ty) {
            const float* srcRow = raw + static_cast<size_t>(src.height - 1 - ty) * src.rowFloats;
            std::memcpy(topDown.ptr<float>(ty), srcRow, static_cast<size_t>(src.width) * 4 * sizeof(float));
        }
        analysisPtr = analyzeFrameToCache(topDown, h, params.remove_bg);
        if (cache) cache->store(analysisPtr);
    }

    const CachedAnalysis& analysis = *analysisPtr;
    if (analysis.roi.width <= 0 || analysis.roi.height <= 0) {
        return dispatchClear();
    }

    const int rW = analysis.roi.width;
    const int rH = analysis.roi.height;
    const size_t roiPx = static_cast<size_t>(rW) * rH;

    // Upload compact ROI foreground + group map to GPU ONCE per unique frame
    if (st->cachedHash != h || st->cachedW != src.width || st->cachedH != src.height ||
        st->cachedRemoveBg != params.remove_bg || !st->fgRgba8Buf || !st->groupMapBuf) {
        if (!st->ensureBuf(api, st->fgRgba8Buf, st->fgCap, roiPx * 4, CL_MEM_READ_ONLY)) return false;
        if (!st->ensureBuf(api, st->groupMapBuf, st->gmCap, roiPx * sizeof(int16_t), CL_MEM_READ_ONLY)) return false;

        st->hostFgRgba8.resize(roiPx * 4);
        uint8_t* fgOut = st->hostFgRgba8.data();
        for (int y = 0; y < rH; ++y) {
            const cv::Vec3f* rgbRow = analysis.roi_straight_rgb.ptr<cv::Vec3f>(y);
            const float* aRow = analysis.roi_alpha.ptr<float>(y);
            uint8_t* dFg = fgOut + static_cast<size_t>(y) * rW * 4;
            for (int x = 0; x < rW; ++x) {
                dFg[x * 4 + 0] = static_cast<uint8_t>(std::clamp(rgbRow[x][0], 0.0f, 1.0f) * 255.0f + 0.5f);
                dFg[x * 4 + 1] = static_cast<uint8_t>(std::clamp(rgbRow[x][1], 0.0f, 1.0f) * 255.0f + 0.5f);
                dFg[x * 4 + 2] = static_cast<uint8_t>(std::clamp(rgbRow[x][2], 0.0f, 1.0f) * 255.0f + 0.5f);
                dFg[x * 4 + 3] = static_cast<uint8_t>(std::clamp(aRow[x], 0.0f, 1.0f) * 255.0f + 0.5f);
            }
        }
        if (api->enqueueWriteBuffer(queue, st->fgRgba8Buf, CL_FALSE, 0, roiPx * 4, fgOut, 0, nullptr, nullptr) != CL_SUCCESS) {
            return false;
        }
        if (api->enqueueWriteBuffer(
                queue, st->groupMapBuf, CL_FALSE, 0, roiPx * sizeof(int16_t),
                analysis.roi_group_map.data, 0, nullptr, nullptr) != CL_SUCCESS) {
            return false;
        }
        st->cachedHash = h;
        st->cachedW = src.width;
        st->cachedH = src.height;
        st->cachedRemoveBg = params.remove_bg;
    }

    // 3) Rasterize animated strokes + unified drop shadow in compact ROI and upload
    st->hostStrokeMat.create(rH, rW, CV_8UC4);
    if (params.drop_shadow) st->hostShadowMat.create(rH, rW, CV_8UC1);
    std::vector<float> groupFill;
    cv::Rect dirtyBox;
    bool hasShadow = false;
    bool hasStrokes = renderStrokesRGBA8(
        analysis, params, groupFill, st->hostStrokeMat, dirtyBox,
        params.drop_shadow ? &st->hostShadowMat : nullptr, &hasShadow
    );

    if (!st->ensureBuf(api, st->strokeRgba8Buf, st->strokeCap, roiPx * 4, CL_MEM_READ_ONLY)) return false;
    if (!st->ensureBuf(api, st->shadowU8Buf, st->shadowCap, roiPx, CL_MEM_READ_ONLY)) return false;
    if (hasStrokes) {
        if (api->enqueueWriteBuffer(
                queue, st->strokeRgba8Buf, CL_FALSE, 0, roiPx * 4,
                st->hostStrokeMat.data, 0, nullptr, nullptr) != CL_SUCCESS) {
            return false;
        }
    }
    if (hasShadow) {
        if (api->enqueueWriteBuffer(
                queue, st->shadowU8Buf, CL_FALSE, 0, roiPx,
                st->hostShadowMat.data, 0, nullptr, nullptr) != CL_SUCCESS) {
            return false;
        }
    }

    const int numGroups = static_cast<int>(groupFill.size());
    if (!st->ensureBuf(api, st->groupFillBuf, st->gfCap, std::max(1, numGroups) * sizeof(float), CL_MEM_READ_ONLY)) {
        return false;
    }
    if (numGroups > 0) {
        if (api->enqueueWriteBuffer(
                queue, st->groupFillBuf, CL_FALSE, 0, static_cast<size_t>(numGroups) * sizeof(float),
                groupFill.data(), 0, nullptr, nullptr) != CL_SUCCESS) {
            return false;
        }
    }

    const bool useGlobalFill = (p >= 0.9995f) || (params.draw_order == DrawOrder::AllTogether) || (numGroups <= 1);
    float globalFill = useGlobalFill ? (p >= 0.9995f ? 1.0f : (numGroups > 0 ? groupFill[0] : 0.0f)) : -1.0f;
    int hasStrokesInt = hasStrokes ? 1 : 0;
    int hasShadowInt = hasShadow ? 1 : 0;

    // 4) Single GPU compute dispatch composites shadow + foreground + strokes into Resolve's dst cl_mem
    {
        cl_int e = CL_SUCCESS;
        e |= api->setKernelArg(st->compK, 0, sizeof(cl_mem), &dstMem);
        e |= api->setKernelArg(st->compK, 1, sizeof(cl_mem), &st->fgRgba8Buf);
        e |= api->setKernelArg(st->compK, 2, sizeof(cl_mem), &st->groupMapBuf);
        e |= api->setKernelArg(st->compK, 3, sizeof(cl_mem), &st->strokeRgba8Buf);
        e |= api->setKernelArg(st->compK, 4, sizeof(cl_mem), &st->groupFillBuf);
        e |= api->setKernelArg(st->compK, 5, sizeof(cl_mem), &st->shadowU8Buf);
        e |= api->setKernelArg(st->compK, 6, sizeof(int), &dst.width);
        e |= api->setKernelArg(st->compK, 7, sizeof(int), &dst.height);
        e |= api->setKernelArg(st->compK, 8, sizeof(int), &dst.rowFloats);
        e |= api->setKernelArg(st->compK, 9, sizeof(int), &analysis.roi.x);
        e |= api->setKernelArg(st->compK, 10, sizeof(int), &analysis.roi.y);
        e |= api->setKernelArg(st->compK, 11, sizeof(int), &rW);
        e |= api->setKernelArg(st->compK, 12, sizeof(int), &rH);
        e |= api->setKernelArg(st->compK, 13, sizeof(int), &numGroups);
        e |= api->setKernelArg(st->compK, 14, sizeof(int), &hasStrokesInt);
        e |= api->setKernelArg(st->compK, 15, sizeof(int), &hasShadowInt);
        e |= api->setKernelArg(st->compK, 16, sizeof(float), &globalFill);
        if (e != CL_SUCCESS) return false;
        size_t global[2] = {roundUp(dst.width, 16), roundUp(dst.height, 16)};
        size_t local[2] = {16, 16};
        return api->enqueueNDRangeKernel(queue, st->compK, 2, nullptr, global, local, 0, nullptr, nullptr) == CL_SUCCESS;
    }
}

} // namespace simple_outline
