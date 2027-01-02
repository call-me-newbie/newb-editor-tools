#include "outline_core.hpp"
#include "preset_store.hpp"
#ifdef __APPLE__
  #include "outline_metal.hpp"
#else
  #include "outline_opencl.hpp"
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

constexpr const char* kPluginIdentifier = "org.newbeditortools.ofx.SimpleOutlineFill";
constexpr int kPluginVersionMajor = 1;
constexpr int kPluginVersionMinor = 0;

constexpr const char* kParamTemplate = "ofPreset";
constexpr const char* kParamSavePreset = "ofSavePreset";
constexpr const char* kParamDrawOrder = "drawOrder";
constexpr const char* kParamAnimMode = "animationMode";
constexpr const char* kParamDurationSec = "durationSec";
constexpr const char* kParamOutlineWidth = "outlineWidth";
constexpr const char* kParamOutlineColorMode = "outlineColorMode";
constexpr const char* kParamCustomColor = "customColor";
constexpr const char* kParamRemoveBg = "removeBgMode";
constexpr const char* kParamDropShadow = "ofDropShadow";
constexpr const char* kParamRangeSig = "ofRangeSig";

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
    OfxParamHandle drawOrderParam = nullptr;
    OfxParamHandle animModeParam = nullptr;
    OfxParamHandle durationSecParam = nullptr;
    OfxParamHandle outlineWidthParam = nullptr;
    OfxParamHandle outlineColorModeParam = nullptr;
    OfxParamHandle customColorParam = nullptr;
    OfxParamHandle removeBgParam = nullptr;
    OfxParamHandle dropShadowParam = nullptr;
    OfxParamHandle rangeSigParam = nullptr;
    simple_outline::OutlineCache cache;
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

cv::Mat ofxToCvMatTopDownRGBA32F(const OfxImageView& src, const OfxRectI& targetBounds) {
    const int tw = targetBounds.x2 - targetBounds.x1;
    const int th = targetBounds.y2 - targetBounds.y1;
    cv::Mat dst(th, tw, CV_32FC4, cv::Scalar(0.0f, 0.0f, 0.0f, 0.0f));

    const int nComp = (src.components == kOfxImageComponentRGBA) ? 4 :
                      (src.components == kOfxImageComponentRGB)  ? 3 : 0;
    if (nComp == 0) return dst;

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
    gTimeLineSuite = static_cast<const OfxTimeLineSuiteV1*>(gHost->fetchSuite(gHost->host, kOfxTimeLineSuite, 1));
    if (!gPropSuite || !gEffectSuite || !gParamSuite) {
        return kOfxStatErrMissingHostFeature;
    }
    return kOfxStatOK;
}

OfxStatus actionDescribe(OfxImageEffectHandle effect) {
    OfxPropertySetHandle props = nullptr;
    gEffectSuite->getPropertySet(effect, &props);

    gPropSuite->propSetString(props, kOfxPropLabel, 0, "Simple Outline + Fill");
    gPropSuite->propSetString(props, kOfxPropShortLabel, 0, "Simple Outline + Fill");
    gPropSuite->propSetString(props, kOfxPropLongLabel, 0, "Simple Outline + Fill");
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
    if (simple_outline::isOpenCLAvailable()) {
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

    // 1. Draw Order
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamDrawOrder, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Draw Order");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "All Together traces every outline at the same time before filling (best for logos and drawings). "
            "Left to Right or Right to Left traces shapes one after another (best for text)."
        );
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 0, "All Together (Best for Images)");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 1, "Left to Right (Best for Text)");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 2, "Right to Left (Best for Text)");
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }

    // 2. Animation Mode (In & Out / In Only / Out Only)
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamAnimMode, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Animation");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Choose whether to animate at the start of the clip, the end of the clip, or both."
        );
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 0, "In + Out");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 1, "In Only");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 2, "Out Only");
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }

    // 3. Duration (Seconds)
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeDouble, kParamDurationSec, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Duration (Seconds)");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "How long each outline and color fill animation takes."
        );
        gPropSuite->propSetDouble(p, kOfxParamPropDefault, 0, 1.5);
        gPropSuite->propSetDouble(p, kOfxParamPropMin, 0, 0.2);
        gPropSuite->propSetDouble(p, kOfxParamPropMax, 0, 10.0);
        gPropSuite->propSetDouble(p, kOfxParamPropDisplayMin, 0, 0.2);
        gPropSuite->propSetDouble(p, kOfxParamPropDisplayMax, 0, 5.0);
    }

    // 4. Outline Width
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeDouble, kParamOutlineWidth, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Outline Width");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Thickness of the animated outline stroke."
        );
        gPropSuite->propSetDouble(p, kOfxParamPropDefault, 0, 1.0);
        gPropSuite->propSetDouble(p, kOfxParamPropMin, 0, 1.0);
        gPropSuite->propSetDouble(p, kOfxParamPropMax, 0, 5.0);
        gPropSuite->propSetDouble(p, kOfxParamPropDisplayMin, 0, 1.0);
        gPropSuite->propSetDouble(p, kOfxParamPropDisplayMax, 0, 5.0);
    }

    // 5. Outline Color Mode
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamOutlineColorMode, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Outline Color");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Match Original traces each part in its own logo or text color. "
            "Custom Color draws all outlines in the color picked below."
        );
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 0, "Match Original");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 1, "Custom Color");
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }

    // 6. Custom Color
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeRGB, kParamCustomColor, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Custom Color");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Stroke color used when Outline Color is set to Custom Color."
        );
        double white[3] = {1.0, 1.0, 1.0};
        gPropSuite->propSetDoubleN(p, kOfxParamPropDefault, 3, white);
    }

    // 7. Universal Remove Background
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamRemoveBg, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Remove Background");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Off keeps original PNG or Text+ transparency. "
            "All Matching Color removes the background everywhere including inside letter gaps like P, B, and a. "
            "Outer Only removes only the outer background so inner shapes of the same color stay intact."
        );
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 0, "Off");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 1, "All Matching Color (Best for Text)");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 2, "Outer Only (Keep Inner Shapes)");
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }

    // 8. Drop Shadow toggle
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamDropShadow, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Drop Shadow");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Adds a soft drop shadow behind both the animated outline and the filled text or logo."
        );
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 1);
    }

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
    gParamSuite->paramGetHandle(paramSet, kParamDrawOrder, &data->drawOrderParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamAnimMode, &data->animModeParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamDurationSec, &data->durationSecParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamOutlineWidth, &data->outlineWidthParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamOutlineColorMode, &data->outlineColorModeParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamCustomColor, &data->customColorParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamRemoveBg, &data->removeBgParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamDropShadow, &data->dropShadowParam, nullptr);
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
    if (!propName) return kOfxStatOK;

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

    if (!changeReason || std::strcmp(changeReason, kOfxChangeUserEdited) != 0) {
        return kOfxStatOK;
    }

    if (std::strcmp(propName, kParamSavePreset) == 0) {
        int tpl = 0;
        gParamSuite->paramGetValue(data->templateParam, &tpl);
        if (tpl < 1 || tpl > 3) return kOfxStatOK;
        const int targetSlot = tpl;

        int drawOrder = 0, animMode = 0, colorMode = 0, removeBg = 0, dropShadow = 1;
        double durationSec = 1.5, outlineWidth = 1.0;
        double customR = 1.0, customG = 1.0, customB = 1.0;

        gParamSuite->paramGetValue(data->drawOrderParam, &drawOrder);
        gParamSuite->paramGetValue(data->animModeParam, &animMode);
        gParamSuite->paramGetValue(data->durationSecParam, &durationSec);
        gParamSuite->paramGetValue(data->outlineWidthParam, &outlineWidth);
        gParamSuite->paramGetValue(data->outlineColorModeParam, &colorMode);
        gParamSuite->paramGetValue(data->customColorParam, &customR, &customG, &customB);
        gParamSuite->paramGetValue(data->removeBgParam, &removeBg);
        gParamSuite->paramGetValue(data->dropShadowParam, &dropShadow);

        newb_presets::PresetMap vals;
        vals["drawOrder"] = newb_presets::formatInt(drawOrder);
        vals["animMode"] = newb_presets::formatInt(animMode);
        vals["durationSec"] = newb_presets::formatDouble(durationSec);
        vals["outlineWidth"] = newb_presets::formatDouble(outlineWidth);
        vals["outlineColorMode"] = newb_presets::formatInt(colorMode);
        vals["customColor"] = newb_presets::formatRGB(customR, customG, customB);
        vals["removeBg"] = newb_presets::formatInt(removeBg);
        vals["dropShadow"] = newb_presets::formatInt(dropShadow);

        newb_presets::saveCustomPreset("SimpleOutlineFill", targetSlot, vals);
        return kOfxStatOK;
    }

    if (std::strcmp(propName, kParamTemplate) == 0) {
        int tpl = 0;
        gParamSuite->paramGetValue(data->templateParam, &tpl);

        if (tpl == 0) {
            gParamSuite->paramSetValue(data->drawOrderParam, 0);
            gParamSuite->paramSetValue(data->animModeParam, 0);
            gParamSuite->paramSetValue(data->durationSecParam, 1.5);
            gParamSuite->paramSetValue(data->outlineWidthParam, 1.0);
            gParamSuite->paramSetValue(data->outlineColorModeParam, 0);
            gParamSuite->paramSetValue(data->customColorParam, 1.0, 1.0, 1.0);
            gParamSuite->paramSetValue(data->removeBgParam, 0);
            gParamSuite->paramSetValue(data->dropShadowParam, 1);
        } else if (tpl >= 1 && tpl <= 3) {
            newb_presets::PresetMap vals;
            if (newb_presets::loadCustomPreset("SimpleOutlineFill", tpl, vals)) {
                int iv = 0;
                double dv = 0.0, r = 1.0, g = 1.0, b = 1.0;
                if (newb_presets::getInt(vals, "drawOrder", iv)) gParamSuite->paramSetValue(data->drawOrderParam, std::clamp(iv, 0, 2));
                if (newb_presets::getInt(vals, "animMode", iv)) gParamSuite->paramSetValue(data->animModeParam, std::clamp(iv, 0, 2));
                if (newb_presets::getDouble(vals, "durationSec", dv)) gParamSuite->paramSetValue(data->durationSecParam, std::clamp(dv, 0.2, 10.0));
                if (newb_presets::getDouble(vals, "outlineWidth", dv)) gParamSuite->paramSetValue(data->outlineWidthParam, std::clamp(dv, 1.0, 5.0));
                if (newb_presets::getInt(vals, "outlineColorMode", iv)) gParamSuite->paramSetValue(data->outlineColorModeParam, std::clamp(iv, 0, 1));
                if (newb_presets::getRGB(vals, "customColor", r, g, b)) {
                    gParamSuite->paramSetValue(data->customColorParam, std::clamp(r, 0.0, 1.0), std::clamp(g, 0.0, 1.0), std::clamp(b, 0.0, 1.0));
                }
                if (newb_presets::getInt(vals, "removeBg", iv)) gParamSuite->paramSetValue(data->removeBgParam, std::clamp(iv, 0, 2));
                if (newb_presets::getInt(vals, "dropShadow", iv)) gParamSuite->paramSetValue(data->dropShadowParam, iv != 0 ? 1 : 0);
            }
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

    int drawOrderIdx = 0;
    int animModeIdx = 0;
    double durationSec = 1.5;
    double outlineWidth = 1.0;
    int colorModeIdx = 0;
    double customR = 1.0, customG = 1.0, customB = 1.0;
    int removeBg = 0;
    int dropShadowOn = 1;

    gParamSuite->paramGetValueAtTime(data->drawOrderParam, time, &drawOrderIdx);
    gParamSuite->paramGetValueAtTime(data->animModeParam, time, &animModeIdx);
    gParamSuite->paramGetValueAtTime(data->durationSecParam, time, &durationSec);
    gParamSuite->paramGetValueAtTime(data->outlineWidthParam, time, &outlineWidth);
    gParamSuite->paramGetValueAtTime(data->outlineColorModeParam, time, &colorModeIdx);
    gParamSuite->paramGetValueAtTime(data->customColorParam, time, &customR, &customG, &customB);
    gParamSuite->paramGetValueAtTime(data->removeBgParam, time, &removeBg);
    gParamSuite->paramGetValueAtTime(data->dropShadowParam, time, &dropShadowOn);

    ClipRangeInfo cr = resolveActiveClipRange(effect, data->srcClip, data->dstClip, time, true);
    const double activeStart = cr.start;
    const double activeEnd = cr.end;
    const double fps = cr.fps;
    const double durSec = std::max(0.2, durationSec);
    const bool validSpan = cr.valid;
    const double clipDurSec = validSpan ? ((activeEnd - activeStart) / fps) : durSec * 2.0;

    double progress = 1.0;
    if (animModeIdx == 0) {
        // In & Out
        double effDur = validSpan ? std::min(durSec, clipDurSec * 0.45) : durSec;
        double progIn = std::clamp(((time - activeStart) / fps) / std::max(0.1, effDur), 0.0, 1.0);
        double progOut = validSpan
            ? std::clamp(((activeEnd - time) / fps) / std::max(0.1, effDur), 0.0, 1.0)
            : 1.0;
        progress = std::min(progIn, progOut);
    } else if (animModeIdx == 1) {
        // In Only
        double effDur = validSpan ? std::min(durSec, clipDurSec) : durSec;
        progress = std::clamp(((time - activeStart) / fps) / std::max(0.1, effDur), 0.0, 1.0);
    } else {
        // Out Only
        if (validSpan) {
            double effDur = std::min(durSec, clipDurSec);
            progress = std::clamp(((activeEnd - time) / fps) / std::max(0.1, effDur), 0.0, 1.0);
        } else {
            progress = 1.0;
        }
    }

    OfxImageView srcView;
    OfxImageView dstView;
    if (!fetchImageView(data->dstClip, time, dstView)) {
        return kOfxStatFailed;
    }
    if (!fetchImageView(data->srcClip, time, srcView)) {
        releaseImageView(dstView);
        return kOfxStatFailed;
    }

    simple_outline::OutlineParams params;
    if (drawOrderIdx == 1) {
        params.draw_order = simple_outline::DrawOrder::LeftToRight;
    } else if (drawOrderIdx == 2) {
        params.draw_order = simple_outline::DrawOrder::RightToLeft;
    } else {
        params.draw_order = simple_outline::DrawOrder::AllTogether;
    }
    params.color_mode = (colorModeIdx == 1)
        ? simple_outline::OutlineColorMode::CustomColor
        : simple_outline::OutlineColorMode::MatchOriginal;
    params.custom_color = cv::Vec3f(
        static_cast<float>(std::clamp(customR, 0.0, 1.0)),
        static_cast<float>(std::clamp(customG, 0.0, 1.0)),
        static_cast<float>(std::clamp(customB, 0.0, 1.0))
    );
    params.outline_width = static_cast<float>(std::clamp(outlineWidth, 1.0, 5.0));
    if (removeBg == 1) {
        params.remove_bg = simple_outline::RemoveBgMode::AllMatching;
    } else if (removeBg == 2) {
        params.remove_bg = simple_outline::RemoveBgMode::OuterOnly;
    } else {
        params.remove_bg = simple_outline::RemoveBgMode::Off;
    }
    params.drop_shadow = (dropShadowOn != 0);
    params.progress = static_cast<float>(progress);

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
        auto makeMetalDesc = [](const OfxImageView& v) -> simple_outline::MetalBufferDesc {
            simple_outline::MetalBufferDesc d;
            d.mtlBuffer = v.data;
            d.width = v.bounds.x2 - v.bounds.x1;
            d.height = v.bounds.y2 - v.bounds.y1;
            d.rowFloats = (v.rowBytes > 0) ? (v.rowBytes / static_cast<int>(sizeof(float))) : (d.width * 4);
            return d;
        };

        bool ok = simple_outline::runMetalOutlineAndFill(
            metalCmdQ, makeMetalDesc(dstView), makeMetalDesc(srcView), params, &data->cache
        );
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
        auto makeCLDesc = [](const OfxImageView& v) -> simple_outline::OpenCLBufferDesc {
            simple_outline::OpenCLBufferDesc d;
            d.clMem = v.data;
            d.width = v.bounds.x2 - v.bounds.x1;
            d.height = v.bounds.y2 - v.bounds.y1;
            d.rowFloats = (v.rowBytes > 0) ? (v.rowBytes / static_cast<int>(sizeof(float))) : (d.width * 4);
            return d;
        };

        bool ok = simple_outline::runOpenCLOutlineAndFill(
            openclCmdQ, makeCLDesc(dstView), makeCLDesc(srcView), params, &data->cache
        );
        releaseImageView(srcView);
        releaseImageView(dstView);
        return ok ? kOfxStatOK : kOfxStatGPURenderFailed;
    }
#endif

    // Cross-platform CPU fallback
    const OfxRectI frameBounds = srcView.bounds;
    cv::Mat srcMat = ofxToCvMatTopDownRGBA32F(srcView, frameBounds);
    releaseImageView(srcView);

    cv::Mat outMat = simple_outline::renderOutlineAndFill(srcMat, params, &data->cache);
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

OfxPlugin* getOutlineFillPlugin() {
    return &gPlugin;
}
