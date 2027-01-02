#pragma once

#include <opencv2/core.hpp>

#include <cstdint>
#include <mutex>
#include <string>

namespace simple_cta {

enum class CtaTemplate : int {
    YouTube = 0,
    XTwitter = 1,
    BuyMeACoffee = 2,
    Discord = 3,
    Patreon = 4,
    Instagram = 5,
    TikTok = 6,
    Twitch = 7,
    GitHub = 8,
    Mastodon = 9,
    Bluesky = 10,
    Kofi = 11,
    LinkInDescription = 12,
    UserSocial = 13,
};

constexpr int kNumBuiltInTemplates = 13;

enum class CtaTheme : int {
    Dark = 0,
    Light = 1,
};

enum class CtaEntrance : int {
    SlideUp = 0,
    SlideLeft = 1,
    SlideRight = 2,
    PopScale = 3,
    OutlineFill = 4,
    None = 5,
};

enum class CtaPosition : int {
    BottomCenter = 0,
    TopCenter = 1,
    Center = 2,
    TopRight = 3,
    TopLeft = 4,
    BottomRight = 5,
    BottomLeft = 6,
};

struct CtaParams {
    CtaTemplate social_template = CtaTemplate::YouTube;
    CtaTheme theme = CtaTheme::Dark;

    // Simple editable fields
    std::string title = "Newb Editor";
    std::string subtitle = "@NewbEditorTools";
    std::string button_text = "Subscribe";
    std::string clicked_text = "Subscribed";
    std::string logo_path; // Optional custom PNG/JPG logo
    cv::Vec3f accent_color = cv::Vec3f(1.0f, 0.0f, 0.20f);

    // Frame, animation & layout (matching Simple Showcase)
    CtaEntrance entrance = CtaEntrance::SlideUp;
    float motion_blur = 0.50f;                      // [0 .. 1]
    CtaPosition position = CtaPosition::BottomCenter;
    float card_width_frac = 0.44f;                  // [0.24 .. 0.85] consistent across all templates
    float rounded_corners = 28.0f;                  // [0 .. 100]
    float border_width = 3.0f;                      // [0 .. 20] px at 1080p
    bool drop_shadow = true;

    // Per-frame animation timeline
    float anim_progress = 1.0f;                     // [0 .. 1] entrance/exit card reveal
    float like_anim_t = -1.0f;                      // <0 before click, >=0 seconds since Like click (YouTube)
    float action_anim_t = -1.0f;                    // <0 before click, >=0 seconds since CTA click / pulse
};

constexpr int kMaxMotionBlurSamples = 7;

struct CtaSubSample {
    float cx = 0.0f;
    float cy = 0.0f;
    float halfW = 1.0f;
    float halfH = 1.0f;
    float cornerRadius = 0.0f;
    float cardOpacity = 1.0f;
    float borderTrace = 1.0f;
    float borderOpacity = 1.0f;
};

struct CtaUniforms {
    int width = 0;
    int height = 0;
    int dstRowFloats = 0;
    int texW = 0;

    int texH = 0;
    float texPadPx = 0.0f;
    float borderPx = 0.0f;
    float borderR = 0.95f;

    float borderG = 0.97f;
    float borderB = 1.0f;
    float shadowStrength = 0.80f;
    float shadowOffsetY = 12.0f;

    float shadowTightSigma = 7.0f;
    float shadowWideSigma = 15.0f;
    int mbSamples = 1;
    int padA = 0;

    CtaSubSample samples[kMaxMotionBlurSamples];
};

struct CtaCache {
    std::mutex mutex;
    std::string cachedLogoPath;
    int64_t cachedLogoMtime = 0;
    cv::Mat cachedLogoRGBA;

    std::string cachedCardKey;
    cv::Mat cachedCardRGBA; // Premultiplied CV_32FC4 (texH x texW)
};

CtaUniforms buildCtaUniforms(
    int frameWidth,
    int frameHeight,
    int dstRowFloats,
    const CtaParams& params
);

cv::Mat renderCtaCardTexture(
    const CtaUniforms& uniforms,
    const CtaParams& params,
    CtaCache* cache = nullptr
);

// Cross-platform multi-threaded CPU generator (pure transparent RGBA32F output)
cv::Mat renderCtaCPU(
    int width,
    int height,
    const CtaParams& params,
    CtaCache* cache = nullptr
);

} // namespace simple_cta
