#include "deflicker_core.hpp"
#include "preset_store.hpp"
#ifdef __APPLE__
  #include "metal_backend.hpp"
#else
  #include "opencl_backend.hpp"
#endif

#include "ofxCore.h"
#include "ofxGPURender.h"
#include "ofxImageEffect.h"
#include "ofxParam.h"
#include "ofxProperty.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

#if defined(_WIN32) || defined(_WIN64)
  #define OFX_EXPORT_API __declspec(dllexport)
#else
  #define OFX_EXPORT_API __attribute__((visibility("default")))
#endif

namespace {

constexpr const char* kPluginIdentifier = "org.simpledeflicker.ofx.SimpleDeflicker";
constexpr int kPluginVersionMajor = 2;
constexpr int kPluginVersionMinor = 0;

constexpr const char* kParamTemplate = "dfPreset";
constexpr const char* kParamSavePreset = "dfSavePreset";
constexpr const char* kParamMode = "flickerMode";
constexpr const char* kParamStrength = "strength";
constexpr const char* kParamKeepSharpness = "keepSharpness";

OfxHost* gHost = nullptr;
const OfxPropertySuiteV1* gPropSuite = nullptr;
const OfxImageEffectSuiteV1* gEffectSuite = nullptr;
const OfxParameterSuiteV1* gParamSuite = nullptr;

struct InstanceData {
    OfxImageClipHandle srcClip = nullptr;
    OfxImageClipHandle dstClip = nullptr;
    OfxParamHandle templateParam = nullptr;
    OfxParamHandle savePresetParam = nullptr;
    OfxParamHandle modeParam = nullptr;
    OfxParamHandle strengthParam = nullptr;
    OfxParamHandle keepSharpnessParam = nullptr;
    hybrid_deflicker::DeflickerCache cache;
};

struct OfxImageView {
    void* data = nullptr;
    int rowBytes = 0;
    OfxRectI bounds{0, 0, 0, 0};
    std::string depth;
    std::string components;
    OfxPropertySetHandle handle = nullptr;
};

bool fetchImageView(OfxImageClipHandle clip, double time, OfxImageView& view) {
    OfxPropertySetHandle img = nullptr;
    OfxStatus st = gEffectSuite->clipGetImage(clip, time, nullptr, &img);
    if (st != kOfxStatOK || !img) {
        return false;
    }

    char* depthStr = nullptr;
    char* compStr = nullptr;
    gPropSuite->propGetPointer(img, kOfxImagePropData, 0, &view.data);
    gPropSuite->propGetInt(img, kOfxImagePropRowBytes, 0, &view.rowBytes);
    gPropSuite->propGetIntN(img, kOfxImagePropBounds, 4, &view.bounds.x1);
    gPropSuite->propGetString(img, kOfxImageEffectPropPixelDepth, 0, &depthStr);
    gPropSuite->propGetString(img, kOfxImageEffectPropComponents, 0, &compStr);

    if (!view.data || !depthStr || !compStr ||
        view.bounds.x2 <= view.bounds.x1 || view.bounds.y2 <= view.bounds.y1) {
        gEffectSuite->clipReleaseImage(img);
        return false;
    }

    view.depth = depthStr;
    view.components = compStr;
    view.handle = img;
    return true;
}

void releaseImageView(OfxImageView& view) {
    if (view.handle) {
        gEffectSuite->clipReleaseImage(view.handle);
        view.handle = nullptr;
    }
}

cv::Mat ofxToCvMatRGBA32F(const OfxImageView& src, const OfxRectI& targetBounds) {
    const int tw = targetBounds.x2 - targetBounds.x1;
    const int th = targetBounds.y2 - targetBounds.y1;
    cv::Mat dst(th, tw, CV_32FC4);

    const int nComp = (src.components == kOfxImageComponentRGBA) ? 4 :
                      (src.components == kOfxImageComponentRGB)  ? 3 : 0;
    if (nComp == 0) {
        dst.setTo(cv::Scalar(0.0f, 0.0f, 0.0f, 1.0f));
        return dst;
    }

    const uint8_t* base = static_cast<const uint8_t*>(src.data);
    const int sx1 = src.bounds.x1;
    const int sy1 = src.bounds.y1;
    const int sx2 = src.bounds.x2;
    const int sy2 = src.bounds.y2;

    const bool exactFloatRGBA =
        (src.depth == kOfxBitDepthFloat) && (nComp == 4) &&
        (targetBounds.x1 == sx1) && (targetBounds.x2 == sx2) &&
        (targetBounds.y1 == sy1) && (targetBounds.y2 == sy2);

    cv::parallel_for_(cv::Range(0, th), [&](const cv::Range& range) {
        for (int ty = range.start; ty < range.end; ++ty) {
            const int gy = targetBounds.y1 + ty;
            const int cy = std::clamp(gy, sy1, sy2 - 1);
            const uint8_t* rowPtr = base + static_cast<std::ptrdiff_t>(cy - sy1) * src.rowBytes;
            cv::Vec4f* outRow = dst.ptr<cv::Vec4f>(ty);

            if (exactFloatRGBA) {
                std::memcpy(static_cast<void*>(outRow), rowPtr, static_cast<size_t>(tw) * sizeof(cv::Vec4f));
            } else if (src.depth == kOfxBitDepthFloat) {
                const float* fRow = reinterpret_cast<const float*>(rowPtr);
                for (int tx = 0; tx < tw; ++tx) {
                    const int cx = std::clamp(targetBounds.x1 + tx, sx1, sx2 - 1) - sx1;
                    const float* px = fRow + cx * nComp;
                    outRow[tx] = cv::Vec4f(px[0], px[1], px[2], nComp == 4 ? px[3] : 1.0f);
                }
            } else if (src.depth == kOfxBitDepthShort) {
                constexpr float inv65535 = 1.0f / 65535.0f;
                const uint16_t* sRow = reinterpret_cast<const uint16_t*>(rowPtr);
                for (int tx = 0; tx < tw; ++tx) {
                    const int cx = std::clamp(targetBounds.x1 + tx, sx1, sx2 - 1) - sx1;
                    const uint16_t* px = sRow + cx * nComp;
                    outRow[tx] = cv::Vec4f(
                        px[0] * inv65535, px[1] * inv65535, px[2] * inv65535,
                        nComp == 4 ? px[3] * inv65535 : 1.0f
                    );
                }
            } else if (src.depth == kOfxBitDepthByte) {
                constexpr float inv255 = 1.0f / 255.0f;
                const uint8_t* bRow = rowPtr;
                for (int tx = 0; tx < tw; ++tx) {
                    const int cx = std::clamp(targetBounds.x1 + tx, sx1, sx2 - 1) - sx1;
                    const uint8_t* px = bRow + cx * nComp;
                    outRow[tx] = cv::Vec4f(
                        px[0] * inv255, px[1] * inv255, px[2] * inv255,
                        nComp == 4 ? px[3] * inv255 : 1.0f
                    );
                }
            }
        }
    });
    return dst;
}

void cvMatRGBA32FToOfx(
    const cv::Mat& src,
    const OfxRectI& srcBounds,
    OfxImageView& dst,
    const OfxRectI& renderWindow
) {
    const int nComp = (dst.components == kOfxImageComponentRGBA) ? 4 :
                      (dst.components == kOfxImageComponentRGB)  ? 3 : 0;
    if (nComp == 0 || src.empty()) return;

    const int x1 = std::max(renderWindow.x1, dst.bounds.x1);
    const int y1 = std::max(renderWindow.y1, dst.bounds.y1);
    const int x2 = std::min(renderWindow.x2, dst.bounds.x2);
    const int y2 = std::min(renderWindow.y2, dst.bounds.y2);
    if (x2 <= x1 || y2 <= y1) return;

    uint8_t* base = static_cast<uint8_t*>(dst.data);
    const bool fastFloatRGBA =
        (dst.depth == kOfxBitDepthFloat) && (nComp == 4) &&
        (x1 >= srcBounds.x1) && (x2 <= srcBounds.x1 + src.cols);

    cv::parallel_for_(cv::Range(y1, y2), [&](const cv::Range& range) {
        for (int gy = range.start; gy < range.end; ++gy) {
            const int sy = std::clamp(gy - srcBounds.y1, 0, src.rows - 1);
            const cv::Vec4f* inRow = src.ptr<cv::Vec4f>(sy);
            uint8_t* outRowPtr = base + static_cast<std::ptrdiff_t>(gy - dst.bounds.y1) * dst.rowBytes;

            if (fastFloatRGBA) {
                float* fRow = reinterpret_cast<float*>(outRowPtr) + (x1 - dst.bounds.x1) * 4;
                std::memcpy(fRow, inRow + (x1 - srcBounds.x1), static_cast<size_t>(x2 - x1) * sizeof(cv::Vec4f));
            } else if (dst.depth == kOfxBitDepthFloat) {
                float* fRow = reinterpret_cast<float*>(outRowPtr);
                for (int gx = x1; gx < x2; ++gx) {
                    const int sx = std::clamp(gx - srcBounds.x1, 0, src.cols - 1);
                    const cv::Vec4f& px = inRow[sx];
                    float* o = fRow + (gx - dst.bounds.x1) * nComp;
                    o[0] = px[0]; o[1] = px[1]; o[2] = px[2];
                    if (nComp == 4) o[3] = px[3];
                }
            } else if (dst.depth == kOfxBitDepthShort) {
                uint16_t* sRow = reinterpret_cast<uint16_t*>(outRowPtr);
                for (int gx = x1; gx < x2; ++gx) {
                    const int sx = std::clamp(gx - srcBounds.x1, 0, src.cols - 1);
                    const cv::Vec4f& px = inRow[sx];
                    uint16_t* o = sRow + (gx - dst.bounds.x1) * nComp;
                    o[0] = static_cast<uint16_t>(std::lround(std::clamp(px[0], 0.0f, 1.0f) * 65535.0f));
                    o[1] = static_cast<uint16_t>(std::lround(std::clamp(px[1], 0.0f, 1.0f) * 65535.0f));
                    o[2] = static_cast<uint16_t>(std::lround(std::clamp(px[2], 0.0f, 1.0f) * 65535.0f));
                    if (nComp == 4) o[3] = static_cast<uint16_t>(std::lround(std::clamp(px[3], 0.0f, 1.0f) * 65535.0f));
                }
            } else if (dst.depth == kOfxBitDepthByte) {
                uint8_t* bRow = outRowPtr;
                for (int gx = x1; gx < x2; ++gx) {
                    const int sx = std::clamp(gx - srcBounds.x1, 0, src.cols - 1);
                    const cv::Vec4f& px = inRow[sx];
                    uint8_t* o = bRow + (gx - dst.bounds.x1) * nComp;
                    o[0] = static_cast<uint8_t>(std::lround(std::clamp(px[0], 0.0f, 1.0f) * 255.0f));
                    o[1] = static_cast<uint8_t>(std::lround(std::clamp(px[1], 0.0f, 1.0f) * 255.0f));
                    o[2] = static_cast<uint8_t>(std::lround(std::clamp(px[2], 0.0f, 1.0f) * 255.0f));
                    if (nComp == 4) o[3] = static_cast<uint8_t>(std::lround(std::clamp(px[3], 0.0f, 1.0f) * 255.0f));
                }
            }
        }
    });
}

InstanceData* getInstanceData(OfxImageEffectHandle effect) {
    OfxPropertySetHandle effectProps = nullptr;
    gEffectSuite->getPropertySet(effect, &effectProps);
    void* ptr = nullptr;
    gPropSuite->propGetPointer(effectProps, kOfxPropInstanceData, 0, &ptr);
    return static_cast<InstanceData*>(ptr);
}

OfxStatus actionLoad() {
    if (!gHost) return kOfxStatErrMissingHostFeature;
    gPropSuite = static_cast<const OfxPropertySuiteV1*>(gHost->fetchSuite(gHost->host, kOfxPropertySuite, 1));
    gEffectSuite = static_cast<const OfxImageEffectSuiteV1*>(gHost->fetchSuite(gHost->host, kOfxImageEffectSuite, 1));
    gParamSuite = static_cast<const OfxParameterSuiteV1*>(gHost->fetchSuite(gHost->host, kOfxParameterSuite, 1));
    if (!gPropSuite || !gEffectSuite || !gParamSuite) {
        return kOfxStatErrMissingHostFeature;
    }
    return kOfxStatOK;
}

OfxStatus actionDescribe(OfxImageEffectHandle effect) {
    OfxPropertySetHandle props = nullptr;
    gEffectSuite->getPropertySet(effect, &props);

    gPropSuite->propSetString(props, kOfxPropLabel, 0, "Simple Deflicker");
    gPropSuite->propSetString(props, kOfxPropShortLabel, 0, "Simple Deflicker");
    gPropSuite->propSetString(props, kOfxPropLongLabel, 0, "Simple Deflicker");
    gPropSuite->propSetString(props, kOfxImageEffectPluginPropGrouping, 0, "Newb Editor Tools");

    gPropSuite->propSetString(props, kOfxImageEffectPropSupportedContexts, 0, kOfxImageEffectContextFilter);
    gPropSuite->propSetString(props, kOfxImageEffectPropSupportedContexts, 1, kOfxImageEffectContextGeneral);
    gPropSuite->propSetString(props, kOfxImageEffectPropSupportedPixelDepths, 0, kOfxBitDepthFloat);
    gPropSuite->propSetString(props, kOfxImageEffectPropSupportedPixelDepths, 1, kOfxBitDepthShort);
    gPropSuite->propSetString(props, kOfxImageEffectPropSupportedPixelDepths, 2, kOfxBitDepthByte);

    gPropSuite->propSetInt(props, kOfxImageEffectPluginPropSingleInstance, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPluginPropHostFrameThreading, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPropSupportsMultiResolution, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPropSupportsTiles, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPropTemporalClipAccess, 0, 1);
    gPropSuite->propSetInt(props, kOfxImageEffectPluginPropFieldRenderTwiceAlways, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPropSupportsMultipleClipPARs, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPropSupportsMultipleClipDepths, 0, 0);
    gPropSuite->propSetString(props, kOfxImageEffectPluginRenderThreadSafety, 0, kOfxImageEffectRenderFullySafe);
    gPropSuite->propSetString(props, kOfxImageEffectPropCPURenderSupported, 0, "true");
#ifdef __APPLE__
    gPropSuite->propSetString(props, kOfxImageEffectPropMetalRenderSupported, 0, "true");
#else
    if (hybrid_deflicker::isOpenCLAvailable()) {
        gPropSuite->propSetString(props, kOfxImageEffectPropOpenCLRenderSupported, 0, "true");
    }
#endif
    return kOfxStatOK;
}

OfxStatus actionDescribeInContext(OfxImageEffectHandle effect) {
    OfxPropertySetHandle srcProps = nullptr;
    gEffectSuite->clipDefine(effect, kOfxImageEffectSimpleSourceClipName, &srcProps);
    gPropSuite->propSetString(srcProps, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);
    gPropSuite->propSetString(srcProps, kOfxImageEffectPropSupportedComponents, 1, kOfxImageComponentRGB);
    gPropSuite->propSetInt(srcProps, kOfxImageEffectPropTemporalClipAccess, 0, 1);

    OfxPropertySetHandle dstProps = nullptr;
    gEffectSuite->clipDefine(effect, kOfxImageEffectOutputClipName, &dstProps);
    gPropSuite->propSetString(dstProps, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);
    gPropSuite->propSetString(dstProps, kOfxImageEffectPropSupportedComponents, 1, kOfxImageComponentRGB);

    OfxParamSetHandle paramSet = nullptr;
    gEffectSuite->getParamSet(effect, &paramSet);

    // 0. Template
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamTemplate, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Template");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Pick Default to restore original settings, or load your saved Custom #1, Custom #2, or Custom #3 preset."
        );
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 0, "Default");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 1, "Custom #1");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 2, "Custom #2");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 3, "Custom #3");
        gPropSuite->propSetInt(p, kOfxParamPropAnimates, 0, 0);
        gPropSuite->propSetString(p, kOfxParamPropCacheInvalidation, 0, kOfxParamInvalidateAll);
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypePushButton, kParamSavePreset, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Save Custom Preset");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Saves all current settings into the selected Custom #1, Custom #2, or Custom #3 slot. "
            "Disabled while Default is selected."
        );
        gPropSuite->propSetInt(p, kOfxParamPropEnabled, 0, 0);
    }

    // 1. Flicker Mode (plain-English choice + hover tooltip)
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamMode, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Flicker Mode");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Normal fixes most LED and fairy-light flicker while staying sharpest. "
            "Switch to Heavy if flicker is still visible."
        );
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 0, "Normal (Most Lights)");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 1, "Heavy (Stubborn Flicker)");
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }

    // 2. Deflicker Strength
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeDouble, kParamStrength, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Deflicker Strength");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "How strongly to remove flicker. Leave at 1.0 for full removal, "
            "or lower to blend back toward the original video."
        );
        gPropSuite->propSetDouble(p, kOfxParamPropDefault, 0, 1.0);
        gPropSuite->propSetDouble(p, kOfxParamPropMin, 0, 0.0);
        gPropSuite->propSetDouble(p, kOfxParamPropMax, 0, 1.0);
        gPropSuite->propSetDouble(p, kOfxParamPropDisplayMin, 0, 0.0);
        gPropSuite->propSetDouble(p, kOfxParamPropDisplayMax, 0, 1.0);
    }

    // 3. Keep Sharpness
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeDouble, kParamKeepSharpness, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Keep Sharpness");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Preserves original detail like faces, hair, and text. "
            "Leave at 1.0 for maximum sharpness, or lower slightly if tiny lights still shimmer."
        );
        gPropSuite->propSetDouble(p, kOfxParamPropDefault, 0, 1.0);
        gPropSuite->propSetDouble(p, kOfxParamPropMin, 0, 0.0);
        gPropSuite->propSetDouble(p, kOfxParamPropMax, 0, 1.0);
        gPropSuite->propSetDouble(p, kOfxParamPropDisplayMin, 0, 0.0);
        gPropSuite->propSetDouble(p, kOfxParamPropDisplayMax, 0, 1.0);
    }

    return kOfxStatOK;
}

void updateSaveButtonEnabled(InstanceData* data) {
    if (!data || !data->templateParam || !data->savePresetParam) return;
    int tpl = 0;
    gParamSuite->paramGetValue(data->templateParam, &tpl);
    OfxPropertySetHandle saveProps = nullptr;
    if (gParamSuite->paramGetPropertySet(data->savePresetParam, &saveProps) == kOfxStatOK && saveProps) {
        gPropSuite->propSetInt(saveProps, kOfxParamPropEnabled, 0, (tpl >= 1 && tpl <= 3) ? 1 : 0);
    }
}

OfxStatus actionCreateInstance(OfxImageEffectHandle effect) {
    auto* data = new InstanceData();
    gEffectSuite->clipGetHandle(effect, kOfxImageEffectSimpleSourceClipName, &data->srcClip, nullptr);
    gEffectSuite->clipGetHandle(effect, kOfxImageEffectOutputClipName, &data->dstClip, nullptr);

    OfxParamSetHandle paramSet = nullptr;
    gEffectSuite->getParamSet(effect, &paramSet);
    gParamSuite->paramGetHandle(paramSet, kParamTemplate, &data->templateParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamSavePreset, &data->savePresetParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamMode, &data->modeParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamStrength, &data->strengthParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamKeepSharpness, &data->keepSharpnessParam, nullptr);

    OfxPropertySetHandle effectProps = nullptr;
    gEffectSuite->getPropertySet(effect, &effectProps);
    gPropSuite->propSetPointer(effectProps, kOfxPropInstanceData, 0, data);
    updateSaveButtonEnabled(data);
    return kOfxStatOK;
}

OfxStatus actionDestroyInstance(OfxImageEffectHandle effect) {
    InstanceData* data = getInstanceData(effect);
    delete data;
    OfxPropertySetHandle effectProps = nullptr;
    gEffectSuite->getPropertySet(effect, &effectProps);
    gPropSuite->propSetPointer(effectProps, kOfxPropInstanceData, 0, nullptr);
    return kOfxStatOK;
}

OfxStatus actionInstanceChanged(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs) {
    InstanceData* data = getInstanceData(effect);
    if (!data) return kOfxStatOK;

    char* propName = nullptr;
    char* changeReason = nullptr;
    gPropSuite->propGetString(inArgs, kOfxPropName, 0, &propName);
    gPropSuite->propGetString(inArgs, kOfxPropChangeReason, 0, &changeReason);
    if (propName && std::strcmp(propName, kParamTemplate) == 0) {
        updateSaveButtonEnabled(data);
    }

    if (!propName || !changeReason || std::strcmp(changeReason, kOfxChangeUserEdited) != 0) {
        return kOfxStatOK;
    }

    if (std::strcmp(propName, kParamSavePreset) == 0) {
        int tpl = 0;
        gParamSuite->paramGetValue(data->templateParam, &tpl);
        if (tpl < 1 || tpl > 3) return kOfxStatOK;
        const int targetSlot = tpl;

        int mode = 0;
        double strength = 1.0, keepSharpness = 1.0;
        gParamSuite->paramGetValue(data->modeParam, &mode);
        gParamSuite->paramGetValue(data->strengthParam, &strength);
        gParamSuite->paramGetValue(data->keepSharpnessParam, &keepSharpness);

        newb_presets::PresetMap vals;
        vals["flickerMode"] = newb_presets::formatInt(mode);
        vals["strength"] = newb_presets::formatDouble(strength);
        vals["keepSharpness"] = newb_presets::formatDouble(keepSharpness);

        newb_presets::saveCustomPreset("SimpleDeflicker", targetSlot, vals);
        return kOfxStatOK;
    }

    if (std::strcmp(propName, kParamTemplate) == 0) {
        int tpl = 0;
        gParamSuite->paramGetValue(data->templateParam, &tpl);

        if (tpl == 0) {
            gParamSuite->paramSetValue(data->modeParam, 0);
            gParamSuite->paramSetValue(data->strengthParam, 1.0);
            gParamSuite->paramSetValue(data->keepSharpnessParam, 1.0);
        } else if (tpl >= 1 && tpl <= 3) {
            newb_presets::PresetMap vals;
            if (newb_presets::loadCustomPreset("SimpleDeflicker", tpl, vals)) {
                int iv = 0;
                double dv = 0.0;
                if (newb_presets::getInt(vals, "flickerMode", iv)) gParamSuite->paramSetValue(data->modeParam, std::clamp(iv, 0, 1));
                if (newb_presets::getDouble(vals, "strength", dv)) gParamSuite->paramSetValue(data->strengthParam, std::clamp(dv, 0.0, 1.0));
                if (newb_presets::getDouble(vals, "keepSharpness", dv)) gParamSuite->paramSetValue(data->keepSharpnessParam, std::clamp(dv, 0.0, 1.0));
            }
        }
    }

    return kOfxStatOK;
}

OfxStatus actionGetFramesNeeded(
    OfxImageEffectHandle effect,
    OfxPropertySetHandle inArgs,
    OfxPropertySetHandle outArgs
) {
    double time = 0.0;
    gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);

    int modeVal = 0;
    InstanceData* data = getInstanceData(effect);
    if (data && data->modeParam) {
        gParamSuite->paramGetValueAtTime(data->modeParam, time, &modeVal);
    }

    const double radius = (modeVal == 1) ? 2.0 : 1.0;
    double range[2] = {time - radius, time + radius};
    std::string propName = std::string("OfxImageClipPropFrameRange_") + kOfxImageEffectSimpleSourceClipName;
    gPropSuite->propSetDoubleN(outArgs, propName.c_str(), 2, range);
    return kOfxStatOK;
}

OfxStatus actionGetClipPreferences(OfxImageEffectHandle effect, OfxPropertySetHandle outArgs) {
    (void)effect;
    gPropSuite->propSetInt(outArgs, kOfxImageEffectFrameVarying, 0, 1);
    return kOfxStatOK;
}

OfxStatus actionIsIdentity(
    OfxImageEffectHandle effect,
    OfxPropertySetHandle inArgs,
    OfxPropertySetHandle outArgs
) {
    InstanceData* data = getInstanceData(effect);
    if (!data) return kOfxStatReplyDefault;

    double time = 0.0;
    gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);

    double strength = 1.0;
    gParamSuite->paramGetValueAtTime(data->strengthParam, time, &strength);
    if (strength <= 1e-5) {
        gPropSuite->propSetString(outArgs, kOfxPropName, 0, kOfxImageEffectSimpleSourceClipName);
        gPropSuite->propSetDouble(outArgs, kOfxPropTime, 0, time);
        return kOfxStatOK;
    }
    return kOfxStatReplyDefault;
}

OfxStatus actionRender(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs) {
    InstanceData* data = getInstanceData(effect);
    if (!data) return kOfxStatErrBadHandle;

    double time = 0.0;
    OfxRectI renderWindow{0, 0, 0, 0};
    gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);
    gPropSuite->propGetIntN(inArgs, kOfxImageEffectPropRenderWindow, 4, &renderWindow.x1);

    int modeVal = 0;
    double strengthVal = 1.0;
    double keepSharpVal = 1.0;
    if (data->modeParam) {
        gParamSuite->paramGetValueAtTime(data->modeParam, time, &modeVal);
    }
    if (data->strengthParam) {
        gParamSuite->paramGetValueAtTime(data->strengthParam, time, &strengthVal);
    }
    if (data->keepSharpnessParam) {
        gParamSuite->paramGetValueAtTime(data->keepSharpnessParam, time, &keepSharpVal);
    }

    hybrid_deflicker::DeflickerParams params;
    params.mode = (modeVal == 1) ? hybrid_deflicker::FlickerMode::Heavy : hybrid_deflicker::FlickerMode::Normal;
    params.strength = static_cast<float>(std::clamp(strengthVal, 0.0, 1.0));
    params.keep_sharpness = static_cast<float>(std::clamp(keepSharpVal, 0.0, 1.0));

    const bool wantHeavy = (params.mode == hybrid_deflicker::FlickerMode::Heavy);

    double clipRange[2] = {-1e12, 1e12};
    OfxPropertySetHandle srcClipProps = nullptr;
    if (gEffectSuite->clipGetPropertySet(data->srcClip, &srcClipProps) == kOfxStatOK && srcClipProps) {
        gPropSuite->propGetDoubleN(srcClipProps, kOfxImageEffectPropFrameRange, 2, clipRange);
    }

    OfxImageView dstView, currView;
    if (!fetchImageView(data->dstClip, time, dstView)) {
        return kOfxStatFailed;
    }
    if (!fetchImageView(data->srcClip, time, currView)) {
        releaseImageView(dstView);
        return kOfxStatFailed;
    }

#ifdef __APPLE__
    int metalEnabled = 0;
    void* metalCmdQ = nullptr;
    gPropSuite->propGetInt(inArgs, kOfxImageEffectPropMetalEnabled, 0, &metalEnabled);
    if (metalEnabled) {
        gPropSuite->propGetPointer(inArgs, kOfxImageEffectPropMetalCommandQueue, 0, &metalCmdQ);
    }

    if (metalEnabled && metalCmdQ &&
        dstView.depth == kOfxBitDepthFloat && currView.depth == kOfxBitDepthFloat &&
        dstView.components == kOfxImageComponentRGBA && currView.components == kOfxImageComponentRGBA) {
        auto makeMetalDesc = [](const OfxImageView& v) -> hybrid_deflicker::MetalBufferDesc {
            hybrid_deflicker::MetalBufferDesc d;
            d.mtlBuffer = v.data;
            d.width = v.bounds.x2 - v.bounds.x1;
            d.height = v.bounds.y2 - v.bounds.y1;
            d.rowFloats = (v.rowBytes > 0) ? (v.rowBytes / static_cast<int>(sizeof(float))) : (d.width * 4);
            return d;
        };

        auto tryFetchMetalNeighbor = [&](double t, OfxImageView& outView) -> bool {
            if (t < clipRange[0] - 1e-4 || t > clipRange[1] + 1e-4) return false;
            if (!fetchImageView(data->srcClip, t, outView)) return false;
            if (outView.depth != kOfxBitDepthFloat || outView.components != kOfxImageComponentRGBA ||
                (outView.bounds.x2 - outView.bounds.x1) != (currView.bounds.x2 - currView.bounds.x1) ||
                (outView.bounds.y2 - outView.bounds.y1) != (currView.bounds.y2 - currView.bounds.y1)) {
                releaseImageView(outView);
                return false;
            }
            return true;
        };

        OfxImageView prev1View, next1View, prev2View, next2View;
        bool hasP1 = tryFetchMetalNeighbor(time - 1.0, prev1View);
        bool hasN1 = tryFetchMetalNeighbor(time + 1.0, next1View);
        bool hasP2 = (wantHeavy && hasP1) ? tryFetchMetalNeighbor(time - 2.0, prev2View) : false;
        bool hasN2 = (wantHeavy && hasN1) ? tryFetchMetalNeighbor(time + 2.0, next2View) : false;

        auto dstDesc = makeMetalDesc(dstView);
        auto currDesc = makeMetalDesc(currView);
        auto p1Desc = hasP1 ? makeMetalDesc(prev1View) : hybrid_deflicker::MetalBufferDesc{};
        auto n1Desc = hasN1 ? makeMetalDesc(next1View) : hybrid_deflicker::MetalBufferDesc{};
        auto p2Desc = hasP2 ? makeMetalDesc(prev2View) : hybrid_deflicker::MetalBufferDesc{};
        auto n2Desc = hasN2 ? makeMetalDesc(next2View) : hybrid_deflicker::MetalBufferDesc{};

        bool ok = hybrid_deflicker::runMetalDeflicker(
            metalCmdQ, dstDesc, currDesc,
            hasP1 ? &p1Desc : nullptr,
            hasN1 ? &n1Desc : nullptr,
            hasP2 ? &p2Desc : nullptr,
            hasN2 ? &n2Desc : nullptr,
            params, &data->cache
        );

        releaseImageView(prev2View);
        releaseImageView(next2View);
        releaseImageView(prev1View);
        releaseImageView(next1View);
        releaseImageView(currView);
        releaseImageView(dstView);
        return ok ? kOfxStatOK : kOfxStatGPURenderFailed;
    }
#else
    int openclEnabled = 0;
    void* openclCmdQ = nullptr;
    gPropSuite->propGetInt(inArgs, kOfxImageEffectPropOpenCLEnabled, 0, &openclEnabled);
    if (openclEnabled) {
        gPropSuite->propGetPointer(inArgs, kOfxImageEffectPropOpenCLCommandQueue, 0, &openclCmdQ);
    }

    if (openclEnabled && openclCmdQ &&
        dstView.depth == kOfxBitDepthFloat && currView.depth == kOfxBitDepthFloat &&
        dstView.components == kOfxImageComponentRGBA && currView.components == kOfxImageComponentRGBA) {
        auto makeCLDesc = [](const OfxImageView& v) -> hybrid_deflicker::OpenCLBufferDesc {
            hybrid_deflicker::OpenCLBufferDesc d;
            d.clMem = v.data;
            d.width = v.bounds.x2 - v.bounds.x1;
            d.height = v.bounds.y2 - v.bounds.y1;
            d.rowFloats = (v.rowBytes > 0) ? (v.rowBytes / static_cast<int>(sizeof(float))) : (d.width * 4);
            return d;
        };

        auto tryFetchCLNeighbor = [&](double t, OfxImageView& outView) -> bool {
            if (t < clipRange[0] - 1e-4 || t > clipRange[1] + 1e-4) return false;
            if (!fetchImageView(data->srcClip, t, outView)) return false;
            if (outView.depth != kOfxBitDepthFloat || outView.components != kOfxImageComponentRGBA ||
                (outView.bounds.x2 - outView.bounds.x1) != (currView.bounds.x2 - currView.bounds.x1) ||
                (outView.bounds.y2 - outView.bounds.y1) != (currView.bounds.y2 - currView.bounds.y1)) {
                releaseImageView(outView);
                return false;
            }
            return true;
        };

        OfxImageView prev1View, next1View, prev2View, next2View;
        bool hasP1 = tryFetchCLNeighbor(time - 1.0, prev1View);
        bool hasN1 = tryFetchCLNeighbor(time + 1.0, next1View);
        bool hasP2 = (wantHeavy && hasP1) ? tryFetchCLNeighbor(time - 2.0, prev2View) : false;
        bool hasN2 = (wantHeavy && hasN1) ? tryFetchCLNeighbor(time + 2.0, next2View) : false;

        auto dstDesc = makeCLDesc(dstView);
        auto currDesc = makeCLDesc(currView);
        auto p1Desc = hasP1 ? makeCLDesc(prev1View) : hybrid_deflicker::OpenCLBufferDesc{};
        auto n1Desc = hasN1 ? makeCLDesc(next1View) : hybrid_deflicker::OpenCLBufferDesc{};
        auto p2Desc = hasP2 ? makeCLDesc(prev2View) : hybrid_deflicker::OpenCLBufferDesc{};
        auto n2Desc = hasN2 ? makeCLDesc(next2View) : hybrid_deflicker::OpenCLBufferDesc{};

        bool ok = hybrid_deflicker::runOpenCLDeflicker(
            openclCmdQ, dstDesc, currDesc,
            hasP1 ? &p1Desc : nullptr,
            hasN1 ? &n1Desc : nullptr,
            hasP2 ? &p2Desc : nullptr,
            hasN2 ? &n2Desc : nullptr,
            params, &data->cache
        );

        releaseImageView(prev2View);
        releaseImageView(next2View);
        releaseImageView(prev1View);
        releaseImageView(next1View);
        releaseImageView(currView);
        releaseImageView(dstView);
        return ok ? kOfxStatOK : kOfxStatGPURenderFailed;
    }
#endif

    // Cross-platform CPU fallback (Windows, Linux, or non-Metal OFX hosts)
    auto tryFetchNeighbor = [&](double t) -> cv::Mat {
        if (t < clipRange[0] - 1e-4 || t > clipRange[1] + 1e-4) return cv::Mat();
        OfxImageView v;
        if (!fetchImageView(data->srcClip, t, v)) return cv::Mat();
        cv::Mat m = ofxToCvMatRGBA32F(v, currView.bounds);
        releaseImageView(v);
        return m;
    };

    hybrid_deflicker::TemporalWindow win;
    win.curr = ofxToCvMatRGBA32F(currView, currView.bounds);
    const OfxRectI currBounds = currView.bounds;
    releaseImageView(currView);

    win.prev1 = tryFetchNeighbor(time - 1.0);
    win.next1 = tryFetchNeighbor(time + 1.0);
    if (wantHeavy && !win.prev1.empty()) win.prev2 = tryFetchNeighbor(time - 2.0);
    if (wantHeavy && !win.next1.empty()) win.next2 = tryFetchNeighbor(time + 2.0);

    if (gEffectSuite->abort(effect)) {
        releaseImageView(dstView);
        return kOfxStatOK;
    }

    cv::Mat result = hybrid_deflicker::processFrame(win, params, &data->cache);
    cvMatRGBA32FToOfx(result, currBounds, dstView, renderWindow);

    releaseImageView(dstView);
    return kOfxStatOK;
}

void setHost(OfxHost* host) {
    gHost = host;
}

OfxStatus pluginMain(
    const char* action,
    const void* handle,
    OfxPropertySetHandle inArgs,
    OfxPropertySetHandle outArgs
) {
    auto effect = reinterpret_cast<OfxImageEffectHandle>(const_cast<void*>(handle));

    if (std::strcmp(action, kOfxActionLoad) == 0) return actionLoad();
    if (std::strcmp(action, kOfxActionUnload) == 0) return kOfxStatOK;
    if (std::strcmp(action, kOfxActionDescribe) == 0) return actionDescribe(effect);
    if (std::strcmp(action, kOfxImageEffectActionDescribeInContext) == 0) return actionDescribeInContext(effect);
    if (std::strcmp(action, kOfxActionCreateInstance) == 0) return actionCreateInstance(effect);
    if (std::strcmp(action, kOfxActionDestroyInstance) == 0) return actionDestroyInstance(effect);
    if (std::strcmp(action, kOfxActionInstanceChanged) == 0) return actionInstanceChanged(effect, inArgs);
    if (std::strcmp(action, kOfxImageEffectActionGetFramesNeeded) == 0) return actionGetFramesNeeded(effect, inArgs, outArgs);
    if (std::strcmp(action, kOfxImageEffectActionGetClipPreferences) == 0) return actionGetClipPreferences(effect, outArgs);
    if (std::strcmp(action, kOfxImageEffectActionIsIdentity) == 0) return actionIsIdentity(effect, inArgs, outArgs);
    if (std::strcmp(action, kOfxImageEffectActionRender) == 0) return actionRender(effect, inArgs);

    return kOfxStatReplyDefault;
}

OfxPlugin gPlugin = {
    kOfxImageEffectPluginApi,
    1,
    kPluginIdentifier,
    kPluginVersionMajor,
    kPluginVersionMinor,
    setHost,
    pluginMain
};

} // namespace

OfxPlugin* getDeflickerPlugin() {
    return &gPlugin;
}
