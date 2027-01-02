#include "cta_core.hpp"
#include "file_dialog.hpp"
#include "preset_store.hpp"
#ifdef __APPLE__
  #include "cta_metal.hpp"
#else
  #include "cta_opencl.hpp"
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
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr const char* kPluginIdentifier = "org.newbeditortools.ofx.SimpleCallToAction";
constexpr int kPluginVersionMajor = 1;
constexpr int kPluginVersionMinor = 6;

constexpr const char* kParamTemplate = "ctaPreset";
constexpr const char* kParamSavePreset = "ctaSavePreset";
constexpr const char* kParamDeleteTemplate = "ctaDeleteSocialBtn";
constexpr const char* kParamTheme = "ctaTheme";
constexpr const char* kParamTitle = "ctaTitle";
constexpr const char* kParamSubtitle = "ctaSubtitle";
constexpr const char* kParamButtonText = "ctaCustomBtnText";
constexpr const char* kParamClickedText = "ctaCustomDoneText";
constexpr const char* kParamAccentColor = "ctaCustomAccent";
constexpr const char* kParamLogoPath = "ctaLogoPath";
constexpr const char* kParamChooseLogo = "ctaChooseLogoBtn";

constexpr const char* kParamAnimType = "ctaAnimType";
constexpr const char* kParamAnimMode = "ctaAnimMode";
constexpr const char* kParamDurationSec = "ctaDurationSec";
constexpr const char* kParamPosition = "ctaPosition";
constexpr const char* kParamCardWidth = "ctaCardWidth";
constexpr const char* kParamRoundedCorners = "ctaRoundedCorners";
constexpr const char* kParamBorderWidth = "ctaBorderWidth";
constexpr const char* kParamMotionBlur = "ctaMotionBlur";
constexpr const char* kParamDropShadow = "ctaDropShadow";

constexpr const char* kParamAddGroup = "ctaAddSocialGroup";
constexpr const char* kParamNewTemplateName = "ctaNewSocialName";
constexpr const char* kParamAddTemplateBtn = "ctaAddSocialBtn";

constexpr const char* kParamRangeSig = "ctaRangeSig";

struct BuiltInTemplateDef {
    const char* name;
    const char* title;
    const char* subtitle;
    const char* buttonText;
    const char* clickedText;
    double accR;
    double accG;
    double accB;
};

constexpr BuiltInTemplateDef kBuiltInTemplates[simple_cta::kNumBuiltInTemplates] = {
    { "YouTube",             "Newb Editor",              "@NewbEditorTools",                       "Subscribe", "Subscribed", 1.000, 0.000, 0.200 },
    { "X",                   "Newb Editor",              "@NewbEditorTools",                       "Follow",    "Following",  0.945, 0.945, 0.945 },
    { "Buy Me a Coffee",     "Buy Me a Coffee",          "buymeacoffee.com/newbeditor",            "Support",   "Thank You",  1.000, 0.867, 0.000 },
    { "Discord",             "Join Our Discord",         "discord.gg/newbeditor",                  "Join",      "Joined",     0.345, 0.396, 0.949 },
    { "Patreon",             "Support on Patreon",       "patreon.com/newbeditor",                 "Join",      "Member",     1.000, 0.259, 0.302 },
    { "Instagram",           "Newb Editor",              "@newbeditortools",                       "Follow",    "Following",  0.880, 0.190, 0.420 },
    { "TikTok",              "Newb Editor",              "@newbeditortools",                       "Follow",    "Following",  0.996, 0.173, 0.333 },
    { "Twitch",              "Newb Editor",              "twitch.tv/newbeditor",                   "Follow",    "Following",  0.569, 0.275, 1.000 },
    { "GitHub",              "Newb Editor Tools",        "github.com/call-me-newbie",              "Follow",    "Following",  0.945, 0.945, 0.945 },
    { "Mastodon",            "Newb Editor",              "@newbeditor@mastodon.social",            "Follow",    "Following",  0.388, 0.392, 1.000 },
    { "Bluesky",             "Newb Editor",              "@newbeditor.bsky.social",                "Follow",    "Following",  0.000, 0.522, 1.000 },
    { "Ko-fi",               "Support on Ko-fi",         "ko-fi.com/newbeditor",                   "Support",   "Thank You",  1.000, 0.369, 0.357 },
    { "Link in Description", "Links in the description", "Check below for all links and resources", "",         "",           0.055, 0.647, 0.914 },
};

OfxHost* gHost = nullptr;
const OfxPropertySuiteV1* gPropSuite = nullptr;
const OfxImageEffectSuiteV1* gEffectSuite = nullptr;
const OfxParameterSuiteV1* gParamSuite = nullptr;
const OfxTimeLineSuiteV1* gTimeLineSuite = nullptr;

std::mutex gUserSocialsMutex;
std::vector<std::string> gUserSocials;

std::vector<std::string> getUserSocialsSnapshot() {
    std::lock_guard<std::mutex> lock(gUserSocialsMutex);
    return gUserSocials;
}

struct InstanceData {
    OfxImageClipHandle dstClip = nullptr;

    OfxParamHandle templateParam = nullptr;
    OfxParamHandle savePresetParam = nullptr;
    OfxParamHandle deleteTemplateParam = nullptr;
    OfxParamHandle themeParam = nullptr;
    OfxParamHandle titleParam = nullptr;
    OfxParamHandle subtitleParam = nullptr;
    OfxParamHandle buttonTextParam = nullptr;
    OfxParamHandle clickedTextParam = nullptr;
    OfxParamHandle accentColorParam = nullptr;
    OfxParamHandle logoPathParam = nullptr;
    OfxParamHandle chooseLogoParam = nullptr;

    OfxParamHandle animTypeParam = nullptr;
    OfxParamHandle animModeParam = nullptr;
    OfxParamHandle durationSecParam = nullptr;
    OfxParamHandle positionParam = nullptr;
    OfxParamHandle cardWidthParam = nullptr;
    OfxParamHandle roundedCornersParam = nullptr;
    OfxParamHandle borderWidthParam = nullptr;
    OfxParamHandle motionBlurParam = nullptr;
    OfxParamHandle dropShadowParam = nullptr;

    OfxParamHandle newTemplateNameParam = nullptr;
    OfxParamHandle addTemplateBtnParam = nullptr;
    OfxParamHandle rangeSigParam = nullptr;

    simple_cta::CtaCache cache;
};

struct OfxImageView {
    void* data = nullptr;
    int rowBytes = 0;
    OfxRectI bounds{0, 0, 0, 0};
    std::string depth;
    std::string components;
    OfxPropertySetHandle handle = nullptr;
};

std::string sanitizeIniValue(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c == '\r' || c == '\n') c = ' ';
    }
    return out;
}

std::string getStringParam(OfxParamHandle p, double time, bool atTime) {
    if (!p) return "";
    char* raw = nullptr;
    OfxStatus st = atTime
        ? gParamSuite->paramGetValueAtTime(p, time, &raw)
        : gParamSuite->paramGetValue(p, &raw);
    return (st == kOfxStatOK && raw) ? std::string(raw) : std::string();
}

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

newb_presets::PresetMap captureCurrentParams(InstanceData* data) {
    int theme = 0, animType = 0, animMode = 0, position = 0, dropShadow = 1;
    double durSec = 0.50, mb = 0.50, cardW = 44.0, roundC = 28.0, borderW = 3.0;
    double accR = 1.0, accG = 0.0, accB = 0.20;

    gParamSuite->paramGetValue(data->themeParam, &theme);
    gParamSuite->paramGetValue(data->accentColorParam, &accR, &accG, &accB);
    gParamSuite->paramGetValue(data->animTypeParam, &animType);
    gParamSuite->paramGetValue(data->animModeParam, &animMode);
    gParamSuite->paramGetValue(data->durationSecParam, &durSec);
    gParamSuite->paramGetValue(data->positionParam, &position);
    gParamSuite->paramGetValue(data->cardWidthParam, &cardW);
    gParamSuite->paramGetValue(data->roundedCornersParam, &roundC);
    gParamSuite->paramGetValue(data->borderWidthParam, &borderW);
    gParamSuite->paramGetValue(data->motionBlurParam, &mb);
    gParamSuite->paramGetValue(data->dropShadowParam, &dropShadow);

    newb_presets::PresetMap vals;
    vals["theme"] = newb_presets::formatInt(theme);
    vals["title"] = sanitizeIniValue(getStringParam(data->titleParam, 0.0, false));
    vals["subtitle"] = sanitizeIniValue(getStringParam(data->subtitleParam, 0.0, false));
    vals["buttonText"] = sanitizeIniValue(getStringParam(data->buttonTextParam, 0.0, false));
    vals["clickedText"] = sanitizeIniValue(getStringParam(data->clickedTextParam, 0.0, false));
    vals["accentColor"] = newb_presets::formatRGB(accR, accG, accB);
    vals["logoPath"] = sanitizeIniValue(getStringParam(data->logoPathParam, 0.0, false));
    vals["animType"] = newb_presets::formatInt(animType);
    vals["animMode"] = newb_presets::formatInt(animMode);
    vals["durationSec"] = newb_presets::formatDouble(durSec);
    vals["position"] = newb_presets::formatInt(position);
    vals["cardWidth"] = newb_presets::formatDouble(cardW);
    vals["roundedCorners"] = newb_presets::formatDouble(roundC);
    vals["borderWidth"] = newb_presets::formatDouble(borderW);
    vals["motionBlur"] = newb_presets::formatDouble(mb);
    vals["dropShadow"] = newb_presets::formatInt(dropShadow);
    return vals;
}

void applyPresetMapToParams(InstanceData* data, const newb_presets::PresetMap& vals) {
    int iv = 0;
    double dv = 0.0, r = 1.0, g = 0.0, b = 0.20;
    if (newb_presets::getInt(vals, "theme", iv)) gParamSuite->paramSetValue(data->themeParam, std::clamp(iv, 0, 1));
    if (auto it = vals.find("title"); it != vals.end()) gParamSuite->paramSetValue(data->titleParam, it->second.c_str());
    if (auto it = vals.find("subtitle"); it != vals.end()) gParamSuite->paramSetValue(data->subtitleParam, it->second.c_str());
    if (auto it = vals.find("buttonText"); it != vals.end()) gParamSuite->paramSetValue(data->buttonTextParam, it->second.c_str());
    else if (auto itOld = vals.find("customBtnText"); itOld != vals.end()) gParamSuite->paramSetValue(data->buttonTextParam, itOld->second.c_str());
    if (auto it = vals.find("clickedText"); it != vals.end()) gParamSuite->paramSetValue(data->clickedTextParam, it->second.c_str());
    else if (auto itOld = vals.find("customDoneText"); itOld != vals.end()) gParamSuite->paramSetValue(data->clickedTextParam, itOld->second.c_str());
    if (newb_presets::getRGB(vals, "accentColor", r, g, b) || newb_presets::getRGB(vals, "customAccent", r, g, b)) {
        gParamSuite->paramSetValue(data->accentColorParam, std::clamp(r, 0.0, 1.0), std::clamp(g, 0.0, 1.0), std::clamp(b, 0.0, 1.0));
    }
    if (auto it = vals.find("logoPath"); it != vals.end()) gParamSuite->paramSetValue(data->logoPathParam, it->second.c_str());
    if (newb_presets::getInt(vals, "animType", iv)) gParamSuite->paramSetValue(data->animTypeParam, std::clamp(iv, 0, 5));
    if (newb_presets::getInt(vals, "animMode", iv)) gParamSuite->paramSetValue(data->animModeParam, std::clamp(iv, 0, 2));
    if (newb_presets::getDouble(vals, "durationSec", dv)) gParamSuite->paramSetValue(data->durationSecParam, std::clamp(dv, 0.10, 10.0));
    if (newb_presets::getInt(vals, "position", iv)) gParamSuite->paramSetValue(data->positionParam, std::clamp(iv, 0, 6));
    if (newb_presets::getDouble(vals, "cardWidth", dv)) gParamSuite->paramSetValue(data->cardWidthParam, std::clamp(dv, 24.0, 85.0));
    if (newb_presets::getDouble(vals, "roundedCorners", dv)) gParamSuite->paramSetValue(data->roundedCornersParam, std::clamp(dv, 0.0, 100.0));
    if (newb_presets::getDouble(vals, "borderWidth", dv)) gParamSuite->paramSetValue(data->borderWidthParam, std::clamp(dv, 0.0, 20.0));
    if (newb_presets::getDouble(vals, "motionBlur", dv)) gParamSuite->paramSetValue(data->motionBlurParam, std::clamp(dv, 0.0, 1.0));
    if (newb_presets::getInt(vals, "dropShadow", iv)) gParamSuite->paramSetValue(data->dropShadowParam, iv != 0 ? 1 : 0);
}

void applyBuiltInFactoryDefaults(InstanceData* data, int tplIdx, bool resetAllControls) {
    if (tplIdx < 0 || tplIdx >= simple_cta::kNumBuiltInTemplates) return;
    gParamSuite->paramSetValue(data->titleParam, kBuiltInTemplates[tplIdx].title);
    gParamSuite->paramSetValue(data->subtitleParam, kBuiltInTemplates[tplIdx].subtitle);
    gParamSuite->paramSetValue(data->buttonTextParam, kBuiltInTemplates[tplIdx].buttonText);
    gParamSuite->paramSetValue(data->clickedTextParam, kBuiltInTemplates[tplIdx].clickedText);
    gParamSuite->paramSetValue(data->accentColorParam, kBuiltInTemplates[tplIdx].accR,
                               kBuiltInTemplates[tplIdx].accG, kBuiltInTemplates[tplIdx].accB);
    gParamSuite->paramSetValue(data->logoPathParam, "");
    if (resetAllControls) {
        gParamSuite->paramSetValue(data->themeParam, 0);
        gParamSuite->paramSetValue(data->animTypeParam, 0);
        gParamSuite->paramSetValue(data->animModeParam, 0);
        gParamSuite->paramSetValue(data->durationSecParam, 0.50);
        gParamSuite->paramSetValue(data->positionParam, 0);
        gParamSuite->paramSetValue(data->cardWidthParam, 44.0);
        gParamSuite->paramSetValue(data->roundedCornersParam, 28.0);
        gParamSuite->paramSetValue(data->borderWidthParam, 3.0);
        gParamSuite->paramSetValue(data->motionBlurParam, 0.50);
        gParamSuite->paramSetValue(data->dropShadowParam, 1);
    }
}

void updateDynamicControlStates(InstanceData* data) {
    if (!data || !data->templateParam) return;
    int tpl = 0;
    gParamSuite->paramGetValue(data->templateParam, &tpl);
    const std::vector<std::string> userSocials = getUserSocialsSnapshot();
    const int uIdx = tpl - simple_cta::kNumBuiltInTemplates;
    const bool isUserTpl = (uIdx >= 0 && uIdx < static_cast<int>(userSocials.size()));
    const bool isLinkTpl = (tpl == static_cast<int>(simple_cta::CtaTemplate::LinkInDescription));

    if (data->deleteTemplateParam) {
        OfxPropertySetHandle p = nullptr;
        if (gParamSuite->paramGetPropertySet(data->deleteTemplateParam, &p) == kOfxStatOK && p) {
            gPropSuite->propSetInt(p, kOfxParamPropEnabled, 0, isUserTpl ? 1 : 0);
        }
    }
    if (data->buttonTextParam) {
        OfxPropertySetHandle p = nullptr;
        if (gParamSuite->paramGetPropertySet(data->buttonTextParam, &p) == kOfxStatOK && p) {
            gPropSuite->propSetInt(p, kOfxParamPropEnabled, 0, isLinkTpl ? 0 : 1);
        }
    }
    if (data->clickedTextParam) {
        OfxPropertySetHandle p = nullptr;
        if (gParamSuite->paramGetPropertySet(data->clickedTextParam, &p) == kOfxStatOK && p) {
            gPropSuite->propSetInt(p, kOfxParamPropEnabled, 0, isLinkTpl ? 0 : 1);
        }
    }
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

    gPropSuite->propSetString(props, kOfxPropLabel, 0, "Simple CTA");
    gPropSuite->propSetString(props, kOfxPropShortLabel, 0, "Simple CTA");
    gPropSuite->propSetString(props, kOfxPropLongLabel, 0, "Simple CTA");
    gPropSuite->propSetString(props, kOfxImageEffectPluginPropGrouping, 0, "Newb Editor Tools");

    gPropSuite->propSetString(props, kOfxImageEffectPropSupportedContexts, 0, kOfxImageEffectContextGenerator);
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
    if (simple_cta::isOpenCLAvailable()) {
        gPropSuite->propSetString(props, kOfxImageEffectPropOpenCLRenderSupported, 0, "true");
    }
#endif
    return kOfxStatOK;
}

OfxStatus actionDescribeInContext(OfxImageEffectHandle effect) {
    OfxPropertySetHandle dstProps = nullptr;
    gEffectSuite->clipDefine(effect, kOfxImageEffectOutputClipName, &dstProps);
    gPropSuite->propSetString(dstProps, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);

    {
        std::lock_guard<std::mutex> lock(gUserSocialsMutex);
        gUserSocials = newb_presets::listUserSocials("SimpleCallToAction");
    }
    const std::vector<std::string> userSocials = getUserSocialsSnapshot();

    OfxParamSetHandle paramSet = nullptr;
    gEffectSuite->getParamSet(effect, &paramSet);

    auto addDouble = [&](const char* id, const char* label, const char* hint,
                         double def, double mn, double mx, double dmn, double dmx) {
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
    };

    auto addString = [&](const char* id, const char* label, const char* hint,
                         const char* def, const char* mode = kOfxParamStringIsSingleLine,
                         const char* parent = nullptr) {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeString, id, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, label);
        gPropSuite->propSetString(p, kOfxParamPropHint, 0, hint);
        gPropSuite->propSetString(p, kOfxParamPropDefault, 0, def);
        gPropSuite->propSetString(p, kOfxParamPropStringMode, 0, mode);
        gPropSuite->propSetString(p, kOfxParamPropCacheInvalidation, 0, kOfxParamInvalidateAll);
        if (parent) gPropSuite->propSetString(p, kOfxParamPropParent, 0, parent);
    };

    // 1. Template + Save Template + Delete Selected Template
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamTemplate, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Template");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Pick a social platform, Link in Description, or any custom template you added below."
        );
        for (int i = 0; i < simple_cta::kNumBuiltInTemplates; ++i) {
            gPropSuite->propSetString(p, kOfxParamPropChoiceOption, i, kBuiltInTemplates[i].name);
        }
        for (size_t i = 0; i < userSocials.size(); ++i) {
            gPropSuite->propSetString(
                p, kOfxParamPropChoiceOption,
                simple_cta::kNumBuiltInTemplates + static_cast<int>(i),
                userSocials[i].c_str()
            );
        }
        gPropSuite->propSetInt(p, kOfxParamPropAnimates, 0, 0);
        gPropSuite->propSetString(p, kOfxParamPropCacheInvalidation, 0, kOfxParamInvalidateAll);
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypePushButton, kParamSavePreset, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Save Template");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Permanently saves your current settings onto the selected template."
        );
    }
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypePushButton, kParamDeleteTemplate, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Delete Selected Template");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Permanently removes the currently selected custom template. Disabled while built-in templates are selected."
        );
        gPropSuite->propSetInt(p, kOfxParamPropEnabled, 0, 0);
    }

    // 2. Theme + Editable Text, Buttons & Native Logo Picker
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamTheme, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Theme");
        gPropSuite->propSetString(p, kOfxParamPropHint, 0, "Choose sleek Dark Mode or clean Light Mode.");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 0, "Dark Mode");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 1, "Light Mode");
        gPropSuite->propSetString(p, kOfxParamPropCacheInvalidation, 0, kOfxParamInvalidateAll);
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }
    addString(kParamTitle, "Name / Title", "Channel name, creator name, or callout title.", "Newb Editor");
    addString(kParamSubtitle, "Handle / Subtitle", "Handle, link text, or subtitle (leave blank to center title).", "@NewbEditorTools");
    addString(kParamButtonText, "Button Text", "Label shown on the button before clicking (supports any language).", "Subscribe");
    addString(kParamClickedText, "Clicked Text", "Label shown on the button after clicking (supports any language).", "Subscribed");
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeRGB, kParamAccentColor, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Accent Color");
        gPropSuite->propSetString(p, kOfxParamPropHint, 0, "Accent color for buttons, custom badges, and sparkle bursts.");
        double col[3] = {1.0, 0.0, 0.20};
        gPropSuite->propSetDoubleN(p, kOfxParamPropDefault, 3, col);
        gPropSuite->propSetString(p, kOfxParamPropCacheInvalidation, 0, kOfxParamInvalidateAll);
    }
    addString(kParamLogoPath, "Custom Logo (PNG/JPG)",
              "Optional path to a PNG or JPG logo. Click Choose Logo below to browse, or leave blank for the official logo.",
              "", kOfxParamStringIsFilePath);
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypePushButton, kParamChooseLogo, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Choose Logo...");
        gPropSuite->propSetString(p, kOfxParamPropHint, 0, "Opens Finder, File Explorer, or your file chooser to pick a PNG or JPG logo.");
    }

    // 3. Animation, Layout & Style (all directly visible in the top section)
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamAnimType, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Animation Type");
        gPropSuite->propSetString(p, kOfxParamPropHint, 0, "How the CTA card enters and exits the screen.");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 0, "Slide Up");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 1, "Slide Left");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 2, "Slide Right");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 3, "Pop + Scale");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 4, "Outline + Fill");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 5, "None");
        gPropSuite->propSetString(p, kOfxParamPropCacheInvalidation, 0, kOfxParamInvalidateAll);
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }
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
    addDouble(kParamDurationSec, "Duration (Seconds)",
              "How long each entrance and exit animation takes in seconds.",
              0.50, 0.10, 10.0, 0.10, 5.0);
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeChoice, kParamPosition, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Position");
        gPropSuite->propSetString(p, kOfxParamPropHint, 0, "Where the CTA card appears on screen.");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 0, "Bottom Center");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 1, "Top Center");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 2, "Center");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 3, "Top Right");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 4, "Top Left");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 5, "Bottom Right");
        gPropSuite->propSetString(p, kOfxParamPropChoiceOption, 6, "Bottom Left");
        gPropSuite->propSetString(p, kOfxParamPropCacheInvalidation, 0, kOfxParamInvalidateAll);
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 0);
    }
    addDouble(kParamCardWidth, "Card Width (%)",
              "Frame width kept consistent across all social templates.",
              44.0, 24.0, 85.0, 24.0, 80.0);
    addDouble(kParamRoundedCorners, "Rounded Corners",
              "Corner roundness of the CTA card frame.",
              28.0, 0.0, 100.0, 0.0, 100.0);
    addDouble(kParamBorderWidth, "Border Width",
              "Thickness of the outer border (automatically matches Dark or Light theme, set to 0 for no border).",
              3.0, 0.0, 20.0, 0.0, 20.0);
    addDouble(kParamMotionBlur, "Motion Blur",
              "Smooth motion blur during slide and pop animations.",
              0.50, 0.0, 1.0, 0.0, 1.0);
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeBoolean, kParamDropShadow, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Drop Shadow");
        gPropSuite->propSetString(p, kOfxParamPropHint, 0, "Adds a soft floating drop shadow behind the card and outline.");
        gPropSuite->propSetInt(p, kOfxParamPropDefault, 0, 1);
    }

    // 4. Collapsible Add A New Template drawer
    {
        OfxPropertySetHandle gp = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypeGroup, kParamAddGroup, &gp);
        gPropSuite->propSetString(gp, kOfxPropLabel, 0, "Add A New Template");
        gPropSuite->propSetInt(gp, kOfxParamPropGroupOpen, 0, 0);
    }
    addString(kParamNewTemplateName, "New Template Name",
              "Name of the new template to add permanently to the Template dropdown (for example Hi5).",
              "", kOfxParamStringIsSingleLine, kParamAddGroup);
    {
        OfxPropertySetHandle p = nullptr;
        gParamSuite->paramDefine(paramSet, kOfxParamTypePushButton, kParamAddTemplateBtn, &p);
        gPropSuite->propSetString(p, kOfxPropLabel, 0, "Add A New Template");
        gPropSuite->propSetString(
            p, kOfxParamPropHint, 0,
            "Permanently adds a new template using all current settings above."
        );
        gPropSuite->propSetString(p, kOfxParamPropParent, 0, kParamAddGroup);
    }

    // Hidden non-persistent clip-range signature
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

OfxStatus actionCreateInstance(OfxImageEffectHandle effect) {
    auto* data = new InstanceData();
    gEffectSuite->clipGetHandle(effect, kOfxImageEffectOutputClipName, &data->dstClip, nullptr);

    OfxParamSetHandle paramSet = nullptr;
    gEffectSuite->getParamSet(effect, &paramSet);
    gParamSuite->paramGetHandle(paramSet, kParamTemplate, &data->templateParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamSavePreset, &data->savePresetParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamDeleteTemplate, &data->deleteTemplateParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamTheme, &data->themeParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamTitle, &data->titleParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamSubtitle, &data->subtitleParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamButtonText, &data->buttonTextParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamClickedText, &data->clickedTextParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamAccentColor, &data->accentColorParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamLogoPath, &data->logoPathParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamChooseLogo, &data->chooseLogoParam, nullptr);

    gParamSuite->paramGetHandle(paramSet, kParamAnimType, &data->animTypeParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamAnimMode, &data->animModeParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamDurationSec, &data->durationSecParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamPosition, &data->positionParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamCardWidth, &data->cardWidthParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamRoundedCorners, &data->roundedCornersParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamBorderWidth, &data->borderWidthParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamMotionBlur, &data->motionBlurParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamDropShadow, &data->dropShadowParam, nullptr);

    gParamSuite->paramGetHandle(paramSet, kParamNewTemplateName, &data->newTemplateNameParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamAddTemplateBtn, &data->addTemplateBtnParam, nullptr);
    gParamSuite->paramGetHandle(paramSet, kParamRangeSig, &data->rangeSigParam, nullptr);

    OfxPropertySetHandle effectProps = nullptr;
    gEffectSuite->getPropertySet(effect, &effectProps);
    gPropSuite->propSetPointer(effectProps, kOfxPropInstanceData, 0, data);

    const std::vector<std::string> userSocials = getUserSocialsSnapshot();
    OfxPropertySetHandle tplProps = nullptr;
    if (gParamSuite->paramGetPropertySet(data->templateParam, &tplProps) == kOfxStatOK && tplProps) {
        for (size_t i = 0; i < userSocials.size(); ++i) {
            gPropSuite->propSetString(
                tplProps, kOfxParamPropChoiceOption,
                simple_cta::kNumBuiltInTemplates + static_cast<int>(i),
                userSocials[i].c_str()
            );
        }
    }

    newb_presets::PresetMap savedYT;
    if (newb_presets::loadNamedPreset("SimpleCallToAction", kBuiltInTemplates[0].name, savedYT)) {
        applyPresetMapToParams(data, savedYT);
    }
    updateDynamicControlStates(data);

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

ClipRangeInfo resolveGeneratorClipRange(
    OfxImageEffectHandle effect,
    OfxImageClipHandle dstClip,
    double time,
    bool hasTime
) {
    ClipRangeInfo info;
    OfxPropertySetHandle dstProps = nullptr;
    OfxPropertySetHandle effectProps = nullptr;
    gEffectSuite->clipGetPropertySet(dstClip, &dstProps);
    gEffectSuite->getPropertySet(effect, &effectProps);

    double dstRange[2] = {0.0, 0.0};
    double tlRange[2] = {0.0, 0.0};
    double effDur = 0.0;
    bool hasTl = false;

    if (dstProps) {
        gPropSuite->propGetDoubleN(dstProps, kOfxImageEffectPropFrameRange, 2, dstRange);
        double clipFps = 0.0;
        if (gPropSuite->propGetDouble(dstProps, kOfxImageEffectPropFrameRate, 0, &clipFps) == kOfxStatOK && clipFps > 0.5) {
            info.fps = clipFps;
        }
    }
    if (effectProps) {
        gPropSuite->propGetDouble(effectProps, kOfxImageEffectInstancePropEffectDuration, 0, &effDur);
        double projFps = 0.0;
        if (info.fps <= 0.5 && gPropSuite->propGetDouble(effectProps, kOfxImageEffectPropFrameRate, 0, &projFps) == kOfxStatOK && projFps > 0.5) {
            info.fps = projFps;
        }
    }
    if (gTimeLineSuite && gTimeLineSuite->getTimeBounds) {
        if (gTimeLineSuite->getTimeBounds(effect, &tlRange[0], &tlRange[1]) == kOfxStatOK) hasTl = true;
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

    if (!info.valid) {
        if (hasTl) consider(tlRange[0], tlRange[1], false);
        consider(dstRange[0], dstRange[1], false);
        if (effDur > 2.0 && effDur < 1000000.0) consider(0.0, effDur - 1.0, false);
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

    if (std::strcmp(propName, kParamTemplate) == 0) {
        updateDynamicControlStates(data);
    }

    if (!changeReason || std::strcmp(changeReason, kOfxChangeUserEdited) != 0) {
        return kOfxStatOK;
    }

    // 1. Choose Logo... -> native OS Finder / File Explorer / Linux file chooser
    if (std::strcmp(propName, kParamChooseLogo) == 0) {
        std::string curPath = getStringParam(data->logoPathParam, 0.0, false);
        std::string picked = newb_dialog::openImageFileDialog(curPath);
        if (!picked.empty()) {
            gParamSuite->paramSetValue(data->logoPathParam, picked.c_str());
        }
        return kOfxStatOK;
    }

    // 2. Save Template (enabled for every built-in and custom template)
    if (std::strcmp(propName, kParamSavePreset) == 0) {
        int tpl = 0;
        gParamSuite->paramGetValue(data->templateParam, &tpl);
        newb_presets::PresetMap vals = captureCurrentParams(data);

        if (tpl >= 0 && tpl < simple_cta::kNumBuiltInTemplates) {
            newb_presets::saveNamedPreset("SimpleCallToAction", kBuiltInTemplates[tpl].name, vals);
        } else {
            const std::vector<std::string> userSocials = getUserSocialsSnapshot();
            int uIdx = tpl - simple_cta::kNumBuiltInTemplates;
            if (uIdx >= 0 && uIdx < static_cast<int>(userSocials.size())) {
                newb_presets::saveUserSocial("SimpleCallToAction", userSocials[uIdx], vals);
            }
        }
        return kOfxStatOK;
    }

    // 3. Add A New Template permanently to the Template dropdown
    if (std::strcmp(propName, kParamAddTemplateBtn) == 0) {
        std::string rawName = getStringParam(data->newTemplateNameParam, 0.0, false);
        std::string cleanName = newb_presets::sanitizeXmlSafeName(rawName);
        if (cleanName.empty()) return kOfxStatOK;

        for (int i = 0; i < simple_cta::kNumBuiltInTemplates; ++i) {
            if (cleanName == kBuiltInTemplates[i].name) return kOfxStatOK;
        }

        newb_presets::PresetMap vals = captureCurrentParams(data);
        if (!newb_presets::saveUserSocial("SimpleCallToAction", cleanName, vals)) {
            return kOfxStatOK;
        }

        int targetIdx = -1;
        {
            std::lock_guard<std::mutex> lock(gUserSocialsMutex);
            auto it = std::find(gUserSocials.begin(), gUserSocials.end(), cleanName);
            if (it == gUserSocials.end()) {
                gUserSocials.push_back(cleanName);
                targetIdx = simple_cta::kNumBuiltInTemplates + static_cast<int>(gUserSocials.size()) - 1;
            } else {
                targetIdx = simple_cta::kNumBuiltInTemplates + static_cast<int>(std::distance(gUserSocials.begin(), it));
            }
        }

        OfxPropertySetHandle tplProps = nullptr;
        if (targetIdx >= simple_cta::kNumBuiltInTemplates &&
            gParamSuite->paramGetPropertySet(data->templateParam, &tplProps) == kOfxStatOK && tplProps) {
            gPropSuite->propSetString(tplProps, kOfxParamPropChoiceOption, targetIdx, cleanName.c_str());
            gParamSuite->paramSetValue(data->templateParam, targetIdx);
        }
        gParamSuite->paramSetValue(data->newTemplateNameParam, "");
        updateDynamicControlStates(data);
        return kOfxStatOK;
    }

    // 5. Delete Selected Template (permanently removes a user-added template)
    if (std::strcmp(propName, kParamDeleteTemplate) == 0) {
        int tpl = 0;
        gParamSuite->paramGetValue(data->templateParam, &tpl);
        int uIdx = tpl - simple_cta::kNumBuiltInTemplates;
        std::string targetName;
        {
            std::lock_guard<std::mutex> lock(gUserSocialsMutex);
            if (uIdx >= 0 && uIdx < static_cast<int>(gUserSocials.size())) {
                targetName = gUserSocials[uIdx];
                gUserSocials.erase(gUserSocials.begin() + uIdx);
            }
        }
        if (targetName.empty()) return kOfxStatOK;

        newb_presets::deleteUserSocial("SimpleCallToAction", targetName);

        const std::vector<std::string> remaining = getUserSocialsSnapshot();
        OfxPropertySetHandle tplProps = nullptr;
        if (gParamSuite->paramGetPropertySet(data->templateParam, &tplProps) == kOfxStatOK && tplProps) {
            gPropSuite->propReset(tplProps, kOfxParamPropChoiceOption);
            for (int i = 0; i < simple_cta::kNumBuiltInTemplates; ++i) {
                gPropSuite->propSetString(tplProps, kOfxParamPropChoiceOption, i, kBuiltInTemplates[i].name);
            }
            for (size_t i = 0; i < remaining.size(); ++i) {
                gPropSuite->propSetString(
                    tplProps, kOfxParamPropChoiceOption,
                    simple_cta::kNumBuiltInTemplates + static_cast<int>(i),
                    remaining[i].c_str()
                );
            }
        }
        gParamSuite->paramSetValue(data->templateParam, 0);
        newb_presets::PresetMap savedYT;
        if (newb_presets::loadNamedPreset("SimpleCallToAction", kBuiltInTemplates[0].name, savedYT)) {
            applyPresetMapToParams(data, savedYT);
        } else {
            applyBuiltInFactoryDefaults(data, 0, true);
        }
        updateDynamicControlStates(data);
        return kOfxStatOK;
    }

    // 6. Switching Template dropdown
    if (std::strcmp(propName, kParamTemplate) == 0) {
        int tpl = 0;
        gParamSuite->paramGetValue(data->templateParam, &tpl);

        if (tpl >= 0 && tpl < simple_cta::kNumBuiltInTemplates) {
            newb_presets::PresetMap saved;
            if (newb_presets::loadNamedPreset("SimpleCallToAction", kBuiltInTemplates[tpl].name, saved)) {
                applyPresetMapToParams(data, saved);
            } else {
                applyBuiltInFactoryDefaults(data, tpl, false);
            }
        } else {
            const std::vector<std::string> userSocials = getUserSocialsSnapshot();
            int uIdx = tpl - simple_cta::kNumBuiltInTemplates;
            if (uIdx >= 0 && uIdx < static_cast<int>(userSocials.size())) {
                newb_presets::PresetMap saved;
                if (newb_presets::loadUserSocial("SimpleCallToAction", userSocials[uIdx], saved)) {
                    applyPresetMapToParams(data, saved);
                }
            }
        }
        updateDynamicControlStates(data);
    }

    return kOfxStatOK;
}

OfxStatus actionGetClipPreferences(OfxImageEffectHandle /*effect*/, OfxPropertySetHandle outArgs) {
    gPropSuite->propSetInt(outArgs, kOfxImageEffectFrameVarying, 0, 1);
    gPropSuite->propSetString(outArgs, kOfxImageEffectPropPreMultiplication, 0, kOfxImagePreMultiplied);
    gPropSuite->propSetString(outArgs, "OfxImageClipPropComponents_Output", 0, kOfxImageComponentRGBA);
    return kOfxStatOK;
}

OfxStatus actionRender(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs) {
    auto* data = getInstanceData(effect);
    if (!data) return kOfxStatErrBadHandle;

    double time = 0.0;
    OfxRectI renderWindow{0, 0, 0, 0};
    gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);
    gPropSuite->propGetIntN(inArgs, kOfxImageEffectPropRenderWindow, 4, &renderWindow.x1);

    int tplIdx = 0, themeIdx = 0, animTypeIdx = 0, animModeIdx = 0, positionIdx = 0, dropShadowOn = 1;
    double durationSec = 0.50, motionBlur = 0.50, cardWidthPct = 44.0, roundedCorners = 28.0, borderWidth = 3.0;
    double accR = 1.0, accG = 0.0, accB = 0.20;

    gParamSuite->paramGetValueAtTime(data->templateParam, time, &tplIdx);
    gParamSuite->paramGetValueAtTime(data->themeParam, time, &themeIdx);
    gParamSuite->paramGetValueAtTime(data->accentColorParam, time, &accR, &accG, &accB);
    gParamSuite->paramGetValueAtTime(data->animTypeParam, time, &animTypeIdx);
    gParamSuite->paramGetValueAtTime(data->animModeParam, time, &animModeIdx);
    gParamSuite->paramGetValueAtTime(data->durationSecParam, time, &durationSec);
    gParamSuite->paramGetValueAtTime(data->positionParam, time, &positionIdx);
    gParamSuite->paramGetValueAtTime(data->cardWidthParam, time, &cardWidthPct);
    gParamSuite->paramGetValueAtTime(data->roundedCornersParam, time, &roundedCorners);
    gParamSuite->paramGetValueAtTime(data->borderWidthParam, time, &borderWidth);
    gParamSuite->paramGetValueAtTime(data->motionBlurParam, time, &motionBlur);
    gParamSuite->paramGetValueAtTime(data->dropShadowParam, time, &dropShadowOn);

    const simple_cta::CtaTemplate resolvedTpl =
        (tplIdx >= 0 && tplIdx < simple_cta::kNumBuiltInTemplates)
            ? static_cast<simple_cta::CtaTemplate>(tplIdx)
            : simple_cta::CtaTemplate::UserSocial;

    ClipRangeInfo cr = resolveGeneratorClipRange(effect, data->dstClip, time, true);
    const double activeStart = cr.start;
    const double activeEnd = cr.end;
    const double fps = cr.fps;
    const double durSec = std::max(0.10, durationSec);
    const bool validSpan = cr.valid;
    const double clipDurSec = validSpan ? ((activeEnd - activeStart) / fps) : durSec * 4.0;
    const double elapsedSec = validSpan ? ((time - activeStart) / fps) : durSec * 2.0;

    double animProg = 1.0;
    double effInDur = 0.0;
    double effOutDur = 0.0;
    if (animTypeIdx != 5) {
        if (animModeIdx == 0) {
            double effDur = validSpan ? std::min(durSec, clipDurSec * 0.38) : durSec;
            effInDur = effDur;
            effOutDur = effDur;
            double pIn = std::clamp(elapsedSec / std::max(0.08, effDur), 0.0, 1.0);
            double pOut = validSpan ? std::clamp(((activeEnd - time) / fps) / std::max(0.08, effDur), 0.0, 1.0) : 1.0;
            animProg = std::min(pIn, pOut);
        } else if (animModeIdx == 1) {
            double effDur = validSpan ? std::min(durSec, clipDurSec * 0.70) : durSec;
            effInDur = effDur;
            animProg = std::clamp(elapsedSec / std::max(0.08, effDur), 0.0, 1.0);
        } else if (validSpan) {
            double effDur = std::min(durSec, clipDurSec * 0.70);
            effOutDur = effDur;
            animProg = std::clamp(((activeEnd - time) / fps) / std::max(0.08, effDur), 0.0, 1.0);
        }
    }

    const double steadySec = std::max(0.45, clipDurSec - effInDur - effOutDur);
    const double afterInSec = elapsedSec - effInDur;
    double likeAnimT = -1.0;
    double actionAnimT = -1.0;
    if (resolvedTpl == simple_cta::CtaTemplate::YouTube) {
        const double likeDelay = std::min(0.35, steadySec * 0.14);
        const double subDelay = likeDelay + std::min(0.60, steadySec * 0.28);
        likeAnimT = afterInSec - likeDelay;
        actionAnimT = afterInSec - subDelay;
    } else {
        const double actDelay = std::min(0.45, steadySec * 0.20);
        actionAnimT = afterInSec - actDelay;
    }

    OfxImageView dstView;
    if (!fetchImageView(data->dstClip, time, dstView)) return kOfxStatFailed;

    simple_cta::CtaParams params;
    params.social_template = resolvedTpl;
    params.theme = (themeIdx == 1) ? simple_cta::CtaTheme::Light : simple_cta::CtaTheme::Dark;
    params.title = getStringParam(data->titleParam, time, true);
    params.subtitle = getStringParam(data->subtitleParam, time, true);
    params.button_text = getStringParam(data->buttonTextParam, time, true);
    params.clicked_text = getStringParam(data->clickedTextParam, time, true);
    params.logo_path = getStringParam(data->logoPathParam, time, true);
    params.accent_color = cv::Vec3f(
        static_cast<float>(std::clamp(accR, 0.0, 1.0)),
        static_cast<float>(std::clamp(accG, 0.0, 1.0)),
        static_cast<float>(std::clamp(accB, 0.0, 1.0))
    );
    params.entrance = static_cast<simple_cta::CtaEntrance>(std::clamp(animTypeIdx, 0, 5));
    params.motion_blur = static_cast<float>(std::clamp(motionBlur, 0.0, 1.0));
    params.position = static_cast<simple_cta::CtaPosition>(std::clamp(positionIdx, 0, 6));
    params.card_width_frac = static_cast<float>(std::clamp(cardWidthPct / 100.0, 0.24, 0.85));
    params.rounded_corners = static_cast<float>(std::clamp(roundedCorners, 0.0, 100.0));
    params.border_width = static_cast<float>(std::clamp(borderWidth, 0.0, 20.0));
    params.drop_shadow = (dropShadowOn != 0);
    params.anim_progress = static_cast<float>(animProg);
    params.like_anim_t = static_cast<float>(likeAnimT);
    params.action_anim_t = static_cast<float>(actionAnimT);

#ifdef __APPLE__
    int metalEnabled = 0;
    void* metalCmdQ = nullptr;
    gPropSuite->propGetInt(inArgs, kOfxImageEffectPropMetalEnabled, 0, &metalEnabled);
    if (metalEnabled) gPropSuite->propGetPointer(inArgs, kOfxImageEffectPropMetalCommandQueue, 0, &metalCmdQ);
    if (metalEnabled && metalCmdQ &&
        dstView.depth == kOfxBitDepthFloat &&
        dstView.components == kOfxImageComponentRGBA) {
        simple_cta::MetalBufferDesc d;
        d.mtlBuffer = dstView.data;
        d.width = dstView.bounds.x2 - dstView.bounds.x1;
        d.height = dstView.bounds.y2 - dstView.bounds.y1;
        d.rowFloats = (dstView.rowBytes > 0) ? (dstView.rowBytes / static_cast<int>(sizeof(float))) : (d.width * 4);
        bool ok = simple_cta::runMetalCta(metalCmdQ, d, params, &data->cache);
        releaseImageView(dstView);
        return ok ? kOfxStatOK : kOfxStatGPURenderFailed;
    }
#else
    int openclEnabled = 0;
    void* openclCmdQ = nullptr;
    gPropSuite->propGetInt(inArgs, kOfxImageEffectPropOpenCLEnabled, 0, &openclEnabled);
    if (openclEnabled) gPropSuite->propGetPointer(inArgs, kOfxImageEffectPropOpenCLCommandQueue, 0, &openclCmdQ);
    if (openclEnabled && openclCmdQ &&
        dstView.depth == kOfxBitDepthFloat &&
        dstView.components == kOfxImageComponentRGBA) {
        simple_cta::OpenCLBufferDesc d;
        d.clMem = dstView.data;
        d.width = dstView.bounds.x2 - dstView.bounds.x1;
        d.height = dstView.bounds.y2 - dstView.bounds.y1;
        d.rowFloats = (dstView.rowBytes > 0) ? (dstView.rowBytes / static_cast<int>(sizeof(float))) : (d.width * 4);
        bool ok = simple_cta::runOpenCLCta(openclCmdQ, d, params, &data->cache);
        releaseImageView(dstView);
        return ok ? kOfxStatOK : kOfxStatGPURenderFailed;
    }
#endif

    const int frameW = dstView.bounds.x2 - dstView.bounds.x1;
    const int frameH = dstView.bounds.y2 - dstView.bounds.y1;
    cv::Mat outMat = simple_cta::renderCtaCPU(frameW, frameH, params, &data->cache);
    cvMatTopDownRGBA32FToOfx(outMat, dstView.bounds, dstView, renderWindow);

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
    if (std::strcmp(action, kOfxImageEffectActionGetRegionOfDefinition) == 0) return kOfxStatReplyDefault;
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

OfxPlugin* getCallToActionPlugin() {
    return &gPlugin;
}
