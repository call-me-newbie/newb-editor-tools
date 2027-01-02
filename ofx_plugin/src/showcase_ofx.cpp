#include "showcase_core.hpp"
#include "preset_store.hpp"
#ifdef __APPLE__
  #include "showcase_metal.hpp"
#else
  #include "showcase_opencl.hpp"
#endif

#include "ofxCore.h"
#include "ofxGPURender.h"
#include "ofxImageEffect.h"
#include "ofxParam.h"
#include "ofxProperty.h"
#include "ofxTimeLine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

namespace {

constexpr const char* kPluginIdentifier = "org.newbeditortools.ofx.SimpleShowcase";
constexpr int kPluginVersionMajor = 1;
constexpr int kPluginVersionMinor = 0;

constexpr const char* kParamTemplate = "scPreset";
constexpr const char* kParamSavePreset = "scSavePreset";
constexpr const char* kParamAnimType = "scAnimType";
constexpr const char* kParamAnimMode = "scAnimMode";
constexpr const char* kParamDurationSec = "scDurationSec";
constexpr const char* kParamMotionBlur = "scMotionBlur";
constexpr const char* kParamPosition = "scPosition";
constexpr const char* kParamCardSize = "scCardSize";
constexpr const char* kParamRoundedCorners = "scRoundedCorners";
constexpr const char* kParamBorderWidth = "scBorderWidth";
constexpr const char* kParamBorderColor = "scBorderColor";
constexpr const char* kParamDropShadow = "scDropShadow";
constexpr const char* kParamBgDimPct = "scBgDimPct";
constexpr const char* kParamTiltDeg = "scTiltDeg";
constexpr const char* kParamSlowZoomOn = "scSlowZoomOn";
constexpr const char* kParamCropGroup = "scCropGroup";
constexpr const char* kParamCropTop = "scCropTop";
constexpr const char* kParamCropBottom = "scCropBottom";
constexpr const char* kParamCropLeft = "scCropLeft";
constexpr const char* kParamCropRight = "scCropRight";
constexpr const char* kParamRangeSig = "scRangeSig";

OfxHost* gHost = nullptr;
const OfxPropertySuiteV1* gPropSuite = nullptr;
const OfxImageEffectSuiteV1* gEffectSuite = nullptr;
const OfxParameterSuiteV1* gParamSuite = nullptr;
const OfxTimeLineSuiteV1* gTimeLineSuite = nullptr;

struct InstanceData {
    OfxImageClipHandle srcClip = nullptr;
    OfxImageClipHandle dstClip = nullptr;
    OfxParamHandle templateParam = nullptr;
    OfxParamHandle savePresetParam = nullptr;
    OfxParamHandle animTypeParam = nullptr;
    OfxParamHandle animModeParam = nullptr;
    OfxParamHandle durationSecParam = nullptr;
    OfxParamHandle motionBlurParam = nullptr;
    OfxParamHandle positionParam = nullptr;
    OfxParamHandle cardSizeParam = nullptr;
    OfxParamHandle roundedCornersParam = nullptr;
    OfxParamHandle borderWidthParam = nullptr;
    OfxParamHandle borderColorParam = nullptr;
    OfxParamHandle dropShadowParam = nullptr;
    OfxParamHandle bgDimPctParam = nullptr;
    OfxParamHandle tiltDegParam = nullptr;
    OfxParamHandle slowZoomOnParam = nullptr;
    OfxParamHandle cropTopParam = nullptr;
    OfxParamHandle cropBottomParam = nullptr;
    OfxParamHandle cropLeftParam = nullptr;
    OfxParamHandle cropRightParam = nullptr;
    OfxParamHandle rangeSigParam = nullptr;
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
    if (gEffectSuite->clipGetImage(clip, time, nullptr, &img) != kOfxStatOK || !img) {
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

cv::Mat ofxToCvMatTopDownRGBA32F(const OfxImageView& src, const OfxRectI& targetBounds) {
    const int tw = targetBounds.x2 - targetBounds.x1;
    const int th = targetBounds.y2 - targetBounds.y1;
    cv::Mat dst(th, tw, CV_32FC4, cv::Scalar(0.0f, 0.0f, 0.0f, 0.0f));
    const int nComp = (src.components == kOfxImageComponentRGBA) ? 4 :
                      (src.components == kOfxImageComponentRGB)  ? 3 : 0;
    if (nComp == 0) return dst;

    const uint8_t* base = static_cast<const uint8_t*>(src.data);
    const int sx1 = src.bounds.x1, sy1 = src.bounds.y1, sx2 = src.bounds.x2, sy2 = src.bounds.y2;
    const bool exactFloatRGBA =
        (src.depth == kOfxBitDepthFloat) && (nComp == 4) &&
        (targetBounds.x1 == sx1) && (targetBounds.x2 == sx2) &&
        (targetBounds.y1 == sy1) && (targetBounds.y2 == sy2);

    cv::parallel_for_(cv::Range(0, th), [&](const cv::Range& range) {
        for (int ty = range.start; ty < range.end; ++ty) {
            const int gy = targetBounds.y2 - 1 - ty;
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
                    outRow[tx] = cv::Vec4f(px[0] * inv65535, px[1] * inv65535, px[2] * inv65535,
                                           nComp == 4 ? px[3] * inv65535 : 1.0f);
                }
            } else if (src.depth == kOfxBitDepthByte) {
                constexpr float inv255 = 1.0f / 255.0f;
                for (int tx = 0; tx < tw; ++tx) {
                    const int cx = std::clamp(targetBounds.x1 + tx, sx1, sx2 - 1) - sx1;
                    const uint8_t* px = rowPtr + cx * nComp;
                    outRow[tx] = cv::Vec4f(px[0] * inv255, px[1] * inv255, px[2] * inv255,
                                           nComp == 4 ? px[3] * inv255 : 1.0f);
                }
            }
        }
    });
    return dst;
}

void cvMatTopDownRGBA32FToOfx(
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
            const int sy = std::clamp(srcBounds.y2 - 1 - gy, 0, src.rows - 1);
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
                for (int gx = x1; gx < x2; ++gx) {
                    const int sx = std::clamp(gx - srcBounds.x1, 0, src.cols - 1);
                    const cv::Vec4f& px = inRow[sx];
                    uint8_t* o = outRowPtr + (gx - dst.bounds.x1) * nComp;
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
    gTimeLineSuite = static_cast<const OfxTimeLineSuiteV1*>(gHost->fetchSuite(gHost->host, kOfxTimeLineSuite, 1));
    return (gPropSuite && gEffectSuite && gParamSuite) ? kOfxStatOK : kOfxStatErrMissingHostFeature;
}

OfxStatus actionDescribe(OfxImageEffectHandle effect) {
    OfxPropertySetHandle props = nullptr;
    gEffectSuite->getPropertySet(effect, &props);

    gPropSuite->propSetString(props, kOfxPropLabel, 0, "Simple Showcase");
    gPropSuite->propSetString(props, kOfxPropShortLabel, 0, "Simple Showcase");
    gPropSuite->propSetString(props, kOfxPropLongLabel, 0, "Simple Showcase");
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
    gPropSuite->propSetInt(props, kOfxImageEffectPropTemporalClipAccess, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPluginPropFieldRenderTwiceAlways, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPropSupportsMultipleClipPARs, 0, 0);
    gPropSuite->propSetInt(props, kOfxImageEffectPropSupportsMultipleClipDepths, 0, 0);
    gPropSuite->propSetString(props, kOfxImageEffectPluginRenderThreadSafety, 0, kOfxImageEffectRenderFullySafe);
    gPropSuite->propSetString(props, kOfxImageEffectPropCPURenderSupported, 0, "true");
#ifdef __APPLE__
    gPropSuite->propSetString(props, kOfxImageEffectPropMetalRenderSupported, 0, "true");
#else
    if (simple_showcase::isOpenCLAvailable()) {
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
    gPropSuite->propSetInt(srcProps, kOfxImageEffectPropTemporalClipAccess, 0, 0);

    OfxPropertySetHandle dstProps = nullptr;
    gEffectSuite->clipDefine(effect, kOfxImageEffectOutputClipName, &dstProps);
    gPropSuite->propSetString(dstProps, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);
    gPropSuite->propSetString(dstProps, kOfxImageEffectPropSupportedComponents, 1, kOfxImageComponentRGB);

    OfxParamSetHandle paramSet = nullptr;
    gEffectSuite->getParamSet(effect, &paramSet);

    auto addDouble = [&](const char* id, const char* label, const char* hint,
                         double def, double mn, double mx, double dmn, double dmx,
                         const char* parent = nullptr) {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeDouble, id, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, label);
        gPropSuite->propSetString(p, kOfxParamPropHint, 0, hint);
        gPropSuite->propSetDouble(p, kOfxParamPropDefault, 0, def);
        gPropSuite->propSetDouble(p, kOfxParamPropMin, 0, mn);
        gPropSuite->propSetDouble(p, kOfxParamPropMax, 0, mx);
        gPropSuite->propSetDouble(p, kOfxParamPropDisplayMin, 0, dmn);
        gPropSuite->propSetDouble(p, kOfxParamPropDisplayMax, 0, dmx);
        gPropSuite->propSetString(p, kOfxParamPropCacheInvalidation, 0, kOfxParamInvalidateAll);
        if (parent) gPropSuite->propSetString(p, kOfxParamPropParent, 0, parent);
    };

    // 1. Predefined Templates & Custom Slots (applies tuned or saved values to controls below)
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamTemplate, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Template");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Pick a starting style for Videos, Websites, or Corner Video, or load your saved Custom #1, Custom #2, or Custom #3 preset. "
            "You can still adjust any control below afterwards."
        );
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 0, "Videos");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 1, "Websites");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 2, "Corner Video");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 3, "Custom #1");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 4, "Custom #2");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 5, "Custom #3");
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
            "Disabled while built-in Videos, Websites, or Corner Video templates are selected."
        );
        gPropSuite->propSetInt(p, kOfxParamPropEnabled, 0, 0);
    }

    // 2. Animation Type
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamAnimType, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Animation Type");
        gPropSuite->propSetString(p, kOfxParamPropHint, 0, "How the showcase card smoothly enters and exits the screen.");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 0, "Slide Up");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 1, "Slide Left");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 2, "Slide Right");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 3, "Pop + Scale");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 4, "Outline + Fill");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 5, "None");
        gPropSuite->propSetString(p, kOfxParamPropCacheInvalidation, 0, kOfxParamInvalidateAll);
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }

    // 3. Animation Mode
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamAnimMode, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Animation");
        gPropSuite->propSetString(p, kOfxParamPropHint, 0, "Animate at the start of the clip, the end of the clip, or both.");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 0, "In + Out");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 1, "In Only");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 2, "Out Only");
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }

    // 4. Duration (Seconds) & Motion Blur
    addDouble(kParamDurationSec, "Duration (Seconds)",
              "How long each entrance and exit animation takes in seconds.",
              0.50, 0.10, 10.0, 0.10, 5.0);
    addDouble(kParamMotionBlur, "Motion Blur",
              "Smooth cinematic motion blur during slide and pop animations.",
              0.50, 0.0, 1.0, 0.0, 1.0);

    // 5. Card Position, Size, Rounded Corners, Border Width & Border Color
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamPosition, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Position");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Where the showcase card appears on screen. Use Top Right (Below YT Card) to leave space above for YouTube info cards."
        );
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 0, "Center");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 1, "Top Right");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 2, "Top Left");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 3, "Bottom Right");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 4, "Bottom Left");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 5, "Top Right (Below YT Card)");
        gPropSuite->propSetString(p, kOfxParamPropCacheInvalidation, 0, kOfxParamInvalidateAll);
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }
    addDouble(kParamCardSize, "Card Size (%)",
              "How large the floating showcase card appears on screen.",
              86.0, 15.0, 100.0, 15.0, 100.0);
    addDouble(kParamRoundedCorners, "Rounded Corners",
              "Corner roundness of the showcase card (0 is sharp square, higher is rounder).",
              26.0, 0.0, 100.0, 0.0, 100.0);
    addDouble(kParamBorderWidth, "Border Width",
              "Thickness of the crisp outer border around the card (set to 0 for no border).",
              5.0, 0.0, 20.0, 0.0, 20.0);
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeRGB, kParamBorderColor, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Border Color");
        gPropSuite->propSetString(p, kOfxParamPropHint, 0, "Color of the border around the showcase card.");
        double col[3] = {0.95, 0.97, 1.0};
        gPropSuite->propSetDoubleN(p, kOfxParamPropDefault, 3, col);
    }
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamDropShadow, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Drop Shadow");
        gPropSuite->propSetString(p, kOfxParamPropHint, 0, "Adds a soft floating drop shadow behind the showcase card and outline.");
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 1);
    }

    // 6. Background Dim (%) (always Transparent so video underneath shows through cleanly)
    addDouble(kParamBgDimPct, "Background Dim (%)",
              "Darkens the video underneath behind the floating card (0 is fully clear, 100 is solid black).",
              75.0, 0.0, 100.0, 0.0, 100.0);

    // 7. Depth & Motion (3D Tilt + Slow Zoom toggle)
    addDouble(kParamTiltDeg, "3D Tilt",
              "Subtle 3D perspective angle left or right (0 is flat).",
              0.0, -20.0, 20.0, -15.0, 15.0);
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamSlowZoomOn, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Slow Zoom");
        gPropSuite->propSetString(p, kOfxParamPropHint, 0, "Adds a gentle continuous zoom-in across the clip so videos, websites, and articles feel alive.");
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 1);
    }

    // 8. Collapsible Crop Edges group
    {
        OfxPropertySetHandle gp = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamCropGroup, &gp);
        gPropSuite->propSetString(gp, kOfxPropLabel, 0, "Crop Edges");
        gPropSuite->propSetInt(gp, kOfxParamPropGroupOpen, 0, 0);
    }
    addDouble(kParamCropTop, "Crop Top (%)", "Trim browser tabs or menu bar from the top edge.", 13.0, 0.0, 45.0, 0.0, 40.0, kParamCropGroup);
    addDouble(kParamCropBottom, "Crop Bottom (%)", "Trim taskbar or dock from the bottom edge.", 7.75, 0.0, 45.0, 0.0, 40.0, kParamCropGroup);
    addDouble(kParamCropLeft, "Crop Left (%)", "Trim sidebars from the left edge.", 0.0, 0.0, 45.0, 0.0, 40.0, kParamCropGroup);
    addDouble(kParamCropRight, "Crop Right (%)", "Trim sidebars or scrollbars from the right edge.", 0.55, 0.0, 45.0, 0.0, 40.0, kParamCropGroup);

    // Hidden non-persistent clip-range signature so trimming/extending a clip always flushes any host render cache
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeInteger, kParamRangeSig, &p);
        gPropSuite->propSetInt(p, kOfxParamPropSecret, 0, 1);
        gPropSuite->propSetInt(p, kOfxParamPropPersistant, 0, 0);
        gPropSuite->propSetInt(p, kOfxParamPropEvaluateOnChange, 0, 1);
        gPropSuite->propSetString(p, kOfxParamPropCacheInvalidation, 0, kOfxParamInvalidateAll);
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }

    return kOfxStatOK;
}

void updateSaveButtonEnabled(InstanceData* data) {
    if (!data || !data->templateParam || !data->savePresetParam) return;
    int tpl = 0;
    gParamSuite->paramGetValue(data->templateParam, &tpl);
    OfxPropertySetHandle saveProps = nullptr;
    if (gParamSuite->paramGetPropertySet(data->savePresetParam, &saveProps) == kOfxStatOK && saveProps) {
        gPropSuite->propSetInt(saveProps, kOfxParamPropEnabled, 0, (tpl >= 3 && tpl <= 5) ? 1 : 0);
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
    gParamSuite->paramGetHandle(paramSet, kParamAnimType, &data->animTypeParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamAnimMode, &data->animModeParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamDurationSec, &data->durationSecParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamMotionBlur, &data->motionBlurParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamPosition, &data->positionParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamCardSize, &data->cardSizeParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamRoundedCorners, &data->roundedCornersParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamBorderWidth, &data->borderWidthParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamBorderColor, &data->borderColorParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamDropShadow, &data->dropShadowParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamBgDimPct, &data->bgDimPctParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamTiltDeg, &data->tiltDegParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamSlowZoomOn, &data->slowZoomOnParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamCropTop, &data->cropTopParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamCropBottom, &data->cropBottomParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamCropLeft, &data->cropLeftParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamCropRight, &data->cropRightParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamRangeSig, &data->rangeSigParam, nullptr);

    OfxPropertySetHandle effectProps = nullptr;
    gEffectSuite->getPropertySet(effect, &effectProps);
    gPropSuite->propSetPointer(effectProps, kOfxPropInstanceData, 0, data);
    updateSaveButtonEnabled(data);
    return kOfxStatOK;
}

OfxStatus actionDestroyInstance(OfxImageEffectHandle effect) {
    auto* data = getInstanceData(effect);
    delete data;
    OfxPropertySetHandle effectProps = nullptr;
    gEffectSuite->getPropertySet(effect, &effectProps);
    gPropSuite->propSetPointer(effectProps, kOfxPropInstanceData, 0, nullptr);
    return kOfxStatOK;
}

struct ClipRangeInfo {
    double start = 0.0;
    double end = 0.0;
    double fps = 30.0;
    bool valid = false;
};

ClipRangeInfo resolveActiveClipRange(
    OfxImageEffectHandle effect,
    OfxImageClipHandle srcClip,
    OfxImageClipHandle dstClip,
    double time,
    bool hasTime
) {
    ClipRangeInfo info;
    OfxPropertySetHandle srcProps = nullptr;
    OfxPropertySetHandle dstProps = nullptr;
    OfxPropertySetHandle effectProps = nullptr;
    gEffectSuite->clipGetPropertySet(srcClip, &srcProps);
    gEffectSuite->clipGetPropertySet(dstClip, &dstProps);
    gEffectSuite->getPropertySet(effect, &effectProps);

    double srcRange[2] = {0.0, 0.0};
    double unmappedRange[2] = {0.0, 0.0};
    double dstRange[2] = {0.0, 0.0};
    double tlRange[2] = {0.0, 0.0};
    double effDur = 0.0;
    bool hasTl = false;

    if (srcProps) {
        gPropSuite->propGetDoubleN(srcProps, kOfxImageEffectPropFrameRange, 2, srcRange);
        gPropSuite->propGetDoubleN(srcProps, kOfxImageEffectPropUnmappedFrameRange, 2, unmappedRange);
        double clipFps = 0.0;
        if (gPropSuite->propGetDouble(srcProps, kOfxImageEffectPropFrameRate, 0, &clipFps) == kOfxStatOK && clipFps > 0.5) {
            info.fps = clipFps;
        }
    }
    if (dstProps) {
        gPropSuite->propGetDoubleN(dstProps, kOfxImageEffectPropFrameRange, 2, dstRange);
    }
    if (effectProps) {
        gPropSuite->propGetDouble(effectProps, kOfxImageEffectInstancePropEffectDuration, 0, &effDur);
    }
    if (gTimeLineSuite && gTimeLineSuite->getTimeBounds) {
        if (gTimeLineSuite->getTimeBounds(effect, &tlRange[0], &tlRange[1]) == kOfxStatOK) {
            hasTl = true;
        }
    }

    auto isValidSpan = [](double a, double b) {
        double s = b - a;
        return std::isfinite(a) && std::isfinite(b) && s > 2.0 && s < 1000000.0;
    };

    // Among all valid ranges containing `time`, pick the tightest span so trimmed clip bounds
    // (from getTimeBounds / Output / EffectDuration) beat full untrimmed source media bounds.
    double bestSpan = 1e18;
    auto consider = [&](double a, double b, bool requireContain) {
        if (!isValidSpan(a, b)) return;
        if (requireContain && hasTime && (time < a - 1.0 || time > b + 1.0)) return;
        double span = b - a;
        if (span < bestSpan) {
            bestSpan = span;
            info.start = a;
            info.end = b;
            info.valid = true;
        }
    };

    if (hasTl) consider(tlRange[0], tlRange[1], true);
    consider(dstRange[0], dstRange[1], true);
    if (effDur > 2.0 && effDur < 1000000.0) consider(0.0, effDur - 1.0, true);
    consider(srcRange[0], srcRange[1], true);
    consider(unmappedRange[0], unmappedRange[1], true);

    if (!info.valid) {
        if (hasTl) consider(tlRange[0], tlRange[1], false);
        consider(dstRange[0], dstRange[1], false);
        if (effDur > 2.0 && effDur < 1000000.0) consider(0.0, effDur - 1.0, false);
        consider(srcRange[0], srcRange[1], false);
        consider(unmappedRange[0], unmappedRange[1], false);
    }

    return info;
}

OfxStatus actionInstanceChanged(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs) {
    auto* data = getInstanceData(effect);
    if (!data) return kOfxStatOK;

    char* propName = nullptr;
    char* changeReason = nullptr;
    gPropSuite->propGetString(inArgs, kOfxPropName, 0, &propName);
    gPropSuite->propGetString(inArgs, kOfxPropChangeReason, 0, &changeReason);

    if (!propName || !changeReason) return kOfxStatOK;

    // When the clip is trimmed or stretched on the timeline, bump hidden rangeSig so host flushes any stale render cache
    if (std::strcmp(propName, kOfxImageEffectSimpleSourceClipName) == 0 && data->rangeSigParam) {
        ClipRangeInfo cr = resolveActiveClipRange(effect, data->srcClip, data->dstClip, 0.0, false);
        int newSig = static_cast<int>((std::llround(cr.start) * 100003LL + std::llround(cr.end)) & 0x7FFFFFFF);
        int curSig = 0;
        gParamSuite->paramGetValue(data->rangeSigParam, &curSig);
        if (newSig != curSig) {
            gParamSuite->paramSetValue(data->rangeSigParam, newSig);
        }
        return kOfxStatOK;
    }

    if (std::strcmp(propName, kParamTemplate) == 0) {
        updateSaveButtonEnabled(data);
    }

    if (std::strcmp(changeReason, kOfxChangeUserEdited) != 0) {
        return kOfxStatOK;
    }

    if (std::strcmp(propName, kParamSavePreset) == 0) {
        int tpl = 0;
        gParamSuite->paramGetValue(data->templateParam, &tpl);
        if (tpl < 3 || tpl > 5) return kOfxStatOK;
        const int targetSlot = tpl - 2;

        int animType = 0, animMode = 0, position = 0, dropShadow = 1, slowZoom = 1;
        double durationSec = 0.50, motionBlur = 0.50, cardSize = 86.0, roundedCorners = 26.0, borderWidth = 5.0;
        double borderR = 0.95, borderG = 0.97, borderB = 1.0;
        double bgDimPct = 75.0, tiltDeg = 0.0;
        double cropT = 13.0, cropB = 7.75, cropL = 0.0, cropR = 0.55;

        gParamSuite->paramGetValue(data->animTypeParam, &animType);
        gParamSuite->paramGetValue(data->animModeParam, &animMode);
        gParamSuite->paramGetValue(data->durationSecParam, &durationSec);
        gParamSuite->paramGetValue(data->motionBlurParam, &motionBlur);
        gParamSuite->paramGetValue(data->positionParam, &position);
        gParamSuite->paramGetValue(data->cardSizeParam, &cardSize);
        gParamSuite->paramGetValue(data->roundedCornersParam, &roundedCorners);
        gParamSuite->paramGetValue(data->borderWidthParam, &borderWidth);
        gParamSuite->paramGetValue(data->borderColorParam, &borderR, &borderG, &borderB);
        gParamSuite->paramGetValue(data->dropShadowParam, &dropShadow);
        gParamSuite->paramGetValue(data->bgDimPctParam, &bgDimPct);
        gParamSuite->paramGetValue(data->tiltDegParam, &tiltDeg);
        gParamSuite->paramGetValue(data->slowZoomOnParam, &slowZoom);
        gParamSuite->paramGetValue(data->cropTopParam, &cropT);
        gParamSuite->paramGetValue(data->cropBottomParam, &cropB);
        gParamSuite->paramGetValue(data->cropLeftParam, &cropL);
        gParamSuite->paramGetValue(data->cropRightParam, &cropR);

        newb_presets::PresetMap vals;
        vals["animType"] = newb_presets::formatInt(animType);
        vals["animMode"] = newb_presets::formatInt(animMode);
        vals["durationSec"] = newb_presets::formatDouble(durationSec);
        vals["motionBlur"] = newb_presets::formatDouble(motionBlur);
        vals["position"] = newb_presets::formatInt(position);
        vals["cardSize"] = newb_presets::formatDouble(cardSize);
        vals["roundedCorners"] = newb_presets::formatDouble(roundedCorners);
        vals["borderWidth"] = newb_presets::formatDouble(borderWidth);
        vals["borderColor"] = newb_presets::formatRGB(borderR, borderG, borderB);
        vals["dropShadow"] = newb_presets::formatInt(dropShadow);
        vals["bgDimPct"] = newb_presets::formatDouble(bgDimPct);
        vals["tiltDeg"] = newb_presets::formatDouble(tiltDeg);
        vals["slowZoomOn"] = newb_presets::formatInt(slowZoom);
        vals["cropTop"] = newb_presets::formatDouble(cropT);
        vals["cropBottom"] = newb_presets::formatDouble(cropB);
        vals["cropLeft"] = newb_presets::formatDouble(cropL);
        vals["cropRight"] = newb_presets::formatDouble(cropR);

        newb_presets::saveCustomPreset("SimpleShowcase", targetSlot, vals);
        return kOfxStatOK;
    }

    if (std::strcmp(propName, kParamTemplate) != 0) {
        return kOfxStatOK;
    }

    int tpl = 0;
    gParamSuite->paramGetValue(data->templateParam, &tpl);

    if (tpl == 0) {
        // Videos: clean flat floating card over dimmed transparent background + YouTube screen crop
        gParamSuite->paramSetValue(data->animTypeParam, 0);        // Slide Up
        gParamSuite->paramSetValue(data->animModeParam, 0);        // In + Out
        gParamSuite->paramSetValue(data->durationSecParam, 0.50);
        gParamSuite->paramSetValue(data->motionBlurParam, 0.50);
        gParamSuite->paramSetValue(data->positionParam, 0);        // Center
        gParamSuite->paramSetValue(data->cardSizeParam, 86.0);
        gParamSuite->paramSetValue(data->roundedCornersParam, 26.0);
        gParamSuite->paramSetValue(data->borderWidthParam, 5.0);
        gParamSuite->paramSetValue(data->borderColorParam, 0.95, 0.97, 1.0);
        gParamSuite->paramSetValue(data->dropShadowParam, 1);
        gParamSuite->paramSetValue(data->bgDimPctParam, 75.0);
        gParamSuite->paramSetValue(data->tiltDegParam, 0.0);
        gParamSuite->paramSetValue(data->slowZoomOnParam, 1);
        gParamSuite->paramSetValue(data->cropTopParam, 13.0);
        gParamSuite->paramSetValue(data->cropBottomParam, 7.75);
        gParamSuite->paramSetValue(data->cropLeftParam, 0.0);
        gParamSuite->paramSetValue(data->cropRightParam, 0.55);
    } else if (tpl == 1) {
        // Websites: sleek angled card with -8 degree 3D tilt + browser edge crop
        gParamSuite->paramSetValue(data->animTypeParam, 0);        // Slide Up
        gParamSuite->paramSetValue(data->animModeParam, 0);        // In + Out
        gParamSuite->paramSetValue(data->durationSecParam, 0.50);
        gParamSuite->paramSetValue(data->motionBlurParam, 0.50);
        gParamSuite->paramSetValue(data->positionParam, 0);        // Center
        gParamSuite->paramSetValue(data->cardSizeParam, 84.0);
        gParamSuite->paramSetValue(data->roundedCornersParam, 30.0);
        gParamSuite->paramSetValue(data->borderWidthParam, 5.0);
        gParamSuite->paramSetValue(data->borderColorParam, 0.96, 0.97, 1.0);
        gParamSuite->paramSetValue(data->dropShadowParam, 1);
        gParamSuite->paramSetValue(data->bgDimPctParam, 75.0);
        gParamSuite->paramSetValue(data->tiltDegParam, -8.0);
        gParamSuite->paramSetValue(data->slowZoomOnParam, 1);
        gParamSuite->paramSetValue(data->cropTopParam, 10.15);
        gParamSuite->paramSetValue(data->cropBottomParam, 7.3);
        gParamSuite->paramSetValue(data->cropLeftParam, 0.25);
        gParamSuite->paramSetValue(data->cropRightParam, 0.8);
    } else if (tpl == 2) {
        // Corner Video: compact PiP preview sitting cleanly below YouTube's top-right info card
        gParamSuite->paramSetValue(data->animTypeParam, 1);        // Slide Left (enters from right edge)
        gParamSuite->paramSetValue(data->animModeParam, 0);        // In + Out
        gParamSuite->paramSetValue(data->durationSecParam, 0.45);
        gParamSuite->paramSetValue(data->motionBlurParam, 0.50);
        gParamSuite->paramSetValue(data->positionParam, 5);        // Top Right (Below YT Card)
        gParamSuite->paramSetValue(data->cardSizeParam, 30.0);
        gParamSuite->paramSetValue(data->roundedCornersParam, 36.0);
        gParamSuite->paramSetValue(data->borderWidthParam, 3.5);
        gParamSuite->paramSetValue(data->borderColorParam, 0.95, 0.97, 1.0);
        gParamSuite->paramSetValue(data->dropShadowParam, 1);
        gParamSuite->paramSetValue(data->bgDimPctParam, 0.0);      // Keep main video 100% bright
        gParamSuite->paramSetValue(data->tiltDegParam, 0.0);
        gParamSuite->paramSetValue(data->slowZoomOnParam, 0);
        gParamSuite->paramSetValue(data->cropTopParam, 0.0);
        gParamSuite->paramSetValue(data->cropBottomParam, 0.0);
        gParamSuite->paramSetValue(data->cropLeftParam, 0.0);
        gParamSuite->paramSetValue(data->cropRightParam, 0.0);
    } else if (tpl >= 3 && tpl <= 5) {
        newb_presets::PresetMap vals;
        if (newb_presets::loadCustomPreset("SimpleShowcase", tpl - 2, vals)) {
            int iv = 0;
            double dv = 0.0, r = 0.95, g = 0.97, b = 1.0;
            if (newb_presets::getInt(vals, "animType", iv)) gParamSuite->paramSetValue(data->animTypeParam, std::clamp(iv, 0, 5));
            if (newb_presets::getInt(vals, "animMode", iv)) gParamSuite->paramSetValue(data->animModeParam, std::clamp(iv, 0, 2));
            if (newb_presets::getDouble(vals, "durationSec", dv)) gParamSuite->paramSetValue(data->durationSecParam, std::clamp(dv, 0.10, 10.0));
            if (newb_presets::getDouble(vals, "motionBlur", dv)) gParamSuite->paramSetValue(data->motionBlurParam, std::clamp(dv, 0.0, 1.0));
            if (newb_presets::getInt(vals, "position", iv)) gParamSuite->paramSetValue(data->positionParam, std::clamp(iv, 0, 5));
            if (newb_presets::getDouble(vals, "cardSize", dv)) gParamSuite->paramSetValue(data->cardSizeParam, std::clamp(dv, 15.0, 100.0));
            if (newb_presets::getDouble(vals, "roundedCorners", dv)) gParamSuite->paramSetValue(data->roundedCornersParam, std::clamp(dv, 0.0, 100.0));
            if (newb_presets::getDouble(vals, "borderWidth", dv)) gParamSuite->paramSetValue(data->borderWidthParam, std::clamp(dv, 0.0, 20.0));
            if (newb_presets::getRGB(vals, "borderColor", r, g, b)) {
                gParamSuite->paramSetValue(data->borderColorParam, std::clamp(r, 0.0, 1.0), std::clamp(g, 0.0, 1.0), std::clamp(b, 0.0, 1.0));
            }
            if (newb_presets::getInt(vals, "dropShadow", iv)) gParamSuite->paramSetValue(data->dropShadowParam, iv != 0 ? 1 : 0);
            if (newb_presets::getDouble(vals, "bgDimPct", dv)) gParamSuite->paramSetValue(data->bgDimPctParam, std::clamp(dv, 0.0, 100.0));
            if (newb_presets::getDouble(vals, "tiltDeg", dv)) gParamSuite->paramSetValue(data->tiltDegParam, std::clamp(dv, -20.0, 20.0));
            if (newb_presets::getInt(vals, "slowZoomOn", iv)) gParamSuite->paramSetValue(data->slowZoomOnParam, iv != 0 ? 1 : 0);
            if (newb_presets::getDouble(vals, "cropTop", dv)) gParamSuite->paramSetValue(data->cropTopParam, std::clamp(dv, 0.0, 45.0));
            if (newb_presets::getDouble(vals, "cropBottom", dv)) gParamSuite->paramSetValue(data->cropBottomParam, std::clamp(dv, 0.0, 45.0));
            if (newb_presets::getDouble(vals, "cropLeft", dv)) gParamSuite->paramSetValue(data->cropLeftParam, std::clamp(dv, 0.0, 45.0));
            if (newb_presets::getDouble(vals, "cropRight", dv)) gParamSuite->paramSetValue(data->cropRightParam, std::clamp(dv, 0.0, 45.0));
        }
    }

    return kOfxStatOK;
}

OfxStatus actionGetClipPreferences(OfxImageEffectHandle /*effect*/, OfxPropertySetHandle outArgs) {
    gPropSuite->propSetInt(outArgs, kOfxImageEffectFrameVarying, 0, 1);
    gPropSuite->propSetString(outArgs, kOfxImageEffectPropPreMultiplication, 0, kOfxImagePreMultiplied);
    return kOfxStatOK;
}

OfxStatus actionGetFramesNeeded(OfxImageEffectHandle /*effect*/, OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
    double time = 0.0;
    gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);
    double range[2] = {time, time};
    gPropSuite->propSetDoubleN(outArgs, "OfxImageClipPropFrameRange_Source", 2, range);
    return kOfxStatOK;
}

OfxStatus actionRender(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs) {
    auto* data = getInstanceData(effect);
    if (!data) return kOfxStatErrBadHandle;

    double time = 0.0;
    OfxRectI renderWindow{0, 0, 0, 0};
    gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);
    gPropSuite->propGetIntN(inArgs, kOfxImageEffectPropRenderWindow, 4, &renderWindow.x1);

    int animTypeIdx = 0, animModeIdx = 0, positionIdx = 0, slowZoomOn = 1, dropShadowOn = 1;
    double durationSec = 0.50, motionBlur = 0.50, cardSizePct = 86.0, roundedCorners = 26.0, borderWidth = 5.0;
    double borderR = 0.95, borderG = 0.97, borderB = 1.0;
    double bgDimPct = 75.0, tiltDeg = 0.0;
    double cropT = 13.0, cropB = 7.75, cropL = 0.0, cropR = 0.55;

    gParamSuite->paramGetValueAtTime(data->animTypeParam, time, &animTypeIdx);
    gParamSuite->paramGetValueAtTime(data->animModeParam, time, &animModeIdx);
    gParamSuite->paramGetValueAtTime(data->durationSecParam, time, &durationSec);
    gParamSuite->paramGetValueAtTime(data->motionBlurParam, time, &motionBlur);
    gParamSuite->paramGetValueAtTime(data->positionParam, time, &positionIdx);
    gParamSuite->paramGetValueAtTime(data->cardSizeParam, time, &cardSizePct);
    gParamSuite->paramGetValueAtTime(data->roundedCornersParam, time, &roundedCorners);
    gParamSuite->paramGetValueAtTime(data->borderWidthParam, time, &borderWidth);
    gParamSuite->paramGetValueAtTime(data->borderColorParam, time, &borderR, &borderG, &borderB);
    gParamSuite->paramGetValueAtTime(data->dropShadowParam, time, &dropShadowOn);
    gParamSuite->paramGetValueAtTime(data->bgDimPctParam, time, &bgDimPct);
    gParamSuite->paramGetValueAtTime(data->tiltDegParam, time, &tiltDeg);
    gParamSuite->paramGetValueAtTime(data->slowZoomOnParam, time, &slowZoomOn);
    gParamSuite->paramGetValueAtTime(data->cropTopParam, time, &cropT);
    gParamSuite->paramGetValueAtTime(data->cropBottomParam, time, &cropB);
    gParamSuite->paramGetValueAtTime(data->cropLeftParam, time, &cropL);
    gParamSuite->paramGetValueAtTime(data->cropRightParam, time, &cropR);

    ClipRangeInfo cr = resolveActiveClipRange(effect, data->srcClip, data->dstClip, time, true);
    const double activeStart = cr.start;
    const double activeEnd = cr.end;
    const double fps = cr.fps;
    const double durSec = std::max(0.10, durationSec);
    const bool validSpan = cr.valid;
    const double clipDurSec = validSpan ? ((activeEnd - activeStart) / fps) : durSec * 2.0;

    double animProg = 1.0;
    if (animTypeIdx != 5) {
        if (animModeIdx == 0) {
            double effDur = validSpan ? std::min(durSec, clipDurSec * 0.45) : durSec;
            double pIn = std::clamp(((time - activeStart) / fps) / std::max(0.08, effDur), 0.0, 1.0);
            double pOut = validSpan ? std::clamp(((activeEnd - time) / fps) / std::max(0.08, effDur), 0.0, 1.0) : 1.0;
            animProg = std::min(pIn, pOut);
        } else if (animModeIdx == 1) {
            double effDur = validSpan ? std::min(durSec, clipDurSec) : durSec;
            animProg = std::clamp(((time - activeStart) / fps) / std::max(0.08, effDur), 0.0, 1.0);
        } else if (validSpan) {
            double effDur = std::min(durSec, clipDurSec);
            animProg = std::clamp(((activeEnd - time) / fps) / std::max(0.08, effDur), 0.0, 1.0);
        }
    }
    const double clipProg = validSpan
        ? std::clamp((time - activeStart) / std::max(1.0, activeEnd - activeStart), 0.0, 1.0)
        : 0.0;

    OfxImageView srcView, dstView;
    if (!fetchImageView(data->dstClip, time, dstView)) return kOfxStatFailed;
    if (!fetchImageView(data->srcClip, time, srcView)) {
        releaseImageView(dstView);
        return kOfxStatFailed;
    }

    simple_showcase::ShowcaseParams params;
    params.entrance = static_cast<simple_showcase::EntranceStyle>(std::clamp(animTypeIdx, 0, 5));
    params.motion_blur = static_cast<float>(std::clamp(motionBlur, 0.0, 1.0));
    params.position = static_cast<simple_showcase::CardPosition>(std::clamp(positionIdx, 0, 5));
    params.card_size = static_cast<float>(std::clamp(cardSizePct / 100.0, 0.15, 1.0));
    params.rounded_corners = static_cast<float>(std::clamp(roundedCorners, 0.0, 100.0));
    params.border_width = static_cast<float>(std::clamp(borderWidth, 0.0, 20.0));
    params.border_color = cv::Vec3f(
        static_cast<float>(std::clamp(borderR, 0.0, 1.0)),
        static_cast<float>(std::clamp(borderG, 0.0, 1.0)),
        static_cast<float>(std::clamp(borderB, 0.0, 1.0))
    );
    params.shadow_strength = (dropShadowOn != 0) ? 0.80f : 0.0f;
    params.background = simple_showcase::BackgroundStyle::Transparent;
    params.bg_dim = static_cast<float>(std::clamp(bgDimPct / 100.0, 0.0, 1.0));
    params.tilt_deg = static_cast<float>(std::clamp(tiltDeg, -20.0, 20.0));
    params.slow_zoom = (slowZoomOn != 0) ? 0.45f : 0.0f;
    params.crop_top = static_cast<float>(std::clamp(cropT / 100.0, 0.0, 0.45));
    params.crop_bottom = static_cast<float>(std::clamp(cropB / 100.0, 0.0, 0.45));
    params.crop_left = static_cast<float>(std::clamp(cropL / 100.0, 0.0, 0.45));
    params.crop_right = static_cast<float>(std::clamp(cropR / 100.0, 0.0, 0.45));
    params.anim_progress = static_cast<float>(animProg);
    params.clip_progress = static_cast<float>(clipProg);

#ifdef __APPLE__
    int metalEnabled = 0;
    void* metalCmdQ = nullptr;
    gPropSuite->propGetInt(inArgs, kOfxImageEffectPropMetalEnabled, 0, &metalEnabled);
    if (metalEnabled) {
        gPropSuite->propGetPointer(inArgs, kOfxImageEffectPropMetalCommandQueue, 0, &metalCmdQ);
    }
    if (metalEnabled && metalCmdQ &&
        dstView.depth == kOfxBitDepthFloat && srcView.depth == kOfxBitDepthFloat &&
        dstView.components == kOfxImageComponentRGBA && srcView.components == kOfxImageComponentRGBA &&
        (dstView.bounds.x2 - dstView.bounds.x1) == (srcView.bounds.x2 - srcView.bounds.x1) &&
        (dstView.bounds.y2 - dstView.bounds.y1) == (srcView.bounds.y2 - srcView.bounds.y1)) {
        auto makeMetal = [](const OfxImageView& v) -> simple_showcase::MetalBufferDesc {
            simple_showcase::MetalBufferDesc d;
            d.mtlBuffer = v.data;
            d.width = v.bounds.x2 - v.bounds.x1;
            d.height = v.bounds.y2 - v.bounds.y1;
            d.rowFloats = (v.rowBytes > 0) ? (v.rowBytes / static_cast<int>(sizeof(float))) : (d.width * 4);
            return d;
        };
        bool ok = simple_showcase::runMetalShowcase(metalCmdQ, makeMetal(dstView), makeMetal(srcView), params);
        releaseImageView(srcView);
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
        dstView.depth == kOfxBitDepthFloat && srcView.depth == kOfxBitDepthFloat &&
        dstView.components == kOfxImageComponentRGBA && srcView.components == kOfxImageComponentRGBA &&
        (dstView.bounds.x2 - dstView.bounds.x1) == (srcView.bounds.x2 - srcView.bounds.x1) &&
        (dstView.bounds.y2 - dstView.bounds.y1) == (srcView.bounds.y2 - srcView.bounds.y1)) {
        auto makeCL = [](const OfxImageView& v) -> simple_showcase::OpenCLBufferDesc {
            simple_showcase::OpenCLBufferDesc d;
            d.clMem = v.data;
            d.width = v.bounds.x2 - v.bounds.x1;
            d.height = v.bounds.y2 - v.bounds.y1;
            d.rowFloats = (v.rowBytes > 0) ? (v.rowBytes / static_cast<int>(sizeof(float))) : (d.width * 4);
            return d;
        };
        bool ok = simple_showcase::runOpenCLShowcase(openclCmdQ, makeCL(dstView), makeCL(srcView), params);
        releaseImageView(srcView);
        releaseImageView(dstView);
        return ok ? kOfxStatOK : kOfxStatGPURenderFailed;
    }
#endif

    const OfxRectI frameBounds = srcView.bounds;
    cv::Mat srcMat = ofxToCvMatTopDownRGBA32F(srcView, frameBounds);
    releaseImageView(srcView);

    cv::Mat outMat = simple_showcase::renderShowcaseCPU(srcMat, params);
    cvMatTopDownRGBA32FToOfx(outMat, frameBounds, dstView, renderWindow);

    releaseImageView(dstView);
    return kOfxStatOK;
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
    if (std::strcmp(action, kOfxImageEffectActionGetClipPreferences) == 0) return actionGetClipPreferences(effect, outArgs);
    if (std::strcmp(action, kOfxImageEffectActionGetFramesNeeded) == 0) return actionGetFramesNeeded(effect, inArgs, outArgs);
    if (std::strcmp(action, kOfxImageEffectActionRender) == 0) return actionRender(effect, inArgs);
    if (std::strcmp(action, kOfxImageEffectActionIsIdentity) == 0) return kOfxStatReplyDefault;
    return kOfxStatReplyDefault;
}

void setHostFunc(OfxHost* hostStruct) {
    gHost = hostStruct;
}

OfxPlugin gPlugin = {
    kOfxImageEffectPluginApi,
    1,
    kPluginIdentifier,
    kPluginVersionMajor,
    kPluginVersionMinor,
    setHostFunc,
    pluginMain
};

} // namespace

OfxPlugin* getShowcasePlugin() {
    return &gPlugin;
}
