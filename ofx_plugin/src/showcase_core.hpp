#pragma once

#include <opencv2/core.hpp>

namespace simple_showcase {

enum class ShowcaseTemplate : int {
    Videos = 0,
    Websites = 1,
    CornerVideo = 2,
};

enum class CardPosition : int {
    Center = 0,
    TopRight = 1,
    TopLeft = 2,
    BottomRight = 3,
    BottomLeft = 4,
    TopRightBelowYTCard = 5,
};

enum class EntranceStyle : int {
    SlideUp = 0,
    SlideLeft = 1,
    SlideRight = 2,
    PopScale = 3,
    OutlineFill = 4,
    None = 5,
};

enum class AnimationMode : int {
    InAndOut = 0,
    InOnly = 1,
    OutOnly = 2,
};

enum class BackgroundStyle : int {
    AmbientBlur = 0,
    StudioDark = 1,
    WarmGradient = 2,
    Transparent = 3,
};

struct ShowcaseParams {
    EntranceStyle entrance = EntranceStyle::SlideUp;
    float motion_blur = 0.50f;                       // [0 .. 1] directional/zoom shutter blur during entrance/exit
    CardPosition position = CardPosition::Center;    // Center or corner PiP placement
    float card_size = 0.86f;                         // [0.15 .. 1.00]
    float rounded_corners = 26.0f;                   // [0 .. 100]
    float border_width = 5.0f;                       // [0 .. 20] px at 1080p
    cv::Vec3f border_color = cv::Vec3f(0.95f, 0.97f, 1.0f);
    float shadow_strength = 0.80f;                   // Always on by default
    BackgroundStyle background = BackgroundStyle::Transparent;
    float bg_dim = 0.75f;                            // [0 .. 1]
    float tilt_deg = 0.0f;                           // [-20 .. +20] degrees
    float slow_zoom = 0.15f;                         // [0 .. 1]
    float crop_top = 0.0f;                           // [0 .. 0.45]
    float crop_bottom = 0.0f;                        // [0 .. 0.45]
    float crop_left = 0.0f;                          // [0 .. 0.45]
    float crop_right = 0.0f;                         // [0 .. 0.45]
    float anim_progress = 1.0f;                      // [0 .. 1] entrance/exit progress
    float clip_progress = 0.5f;                      // [0 .. 1] position across clip (for slow zoom)
};

constexpr int kMaxMotionBlurSamples = 7;

struct ShowcaseSubSample {
    float cx = 0.0f;
    float cy = 0.0f;
    float halfW = 1.0f;
    float halfH = 1.0f;
    float cornerRadius = 0.0f;
    float cardOpacity = 1.0f;
    float borderTrace = 1.0f;   // [0 .. 1] clockwise frame perimeter reveal (1.0 = full frame)
    float borderOpacity = 1.0f; // [0 .. 1] frame border opacity
};

// Precomputed per-frame GPU/CPU uniform block so CPU, Metal, and OpenCL render pixel-identically
struct ShowcaseUniforms {
    int width = 0;
    int height = 0;
    int srcRowFloats = 0;
    int dstRowFloats = 0;

    float srcX1 = 0.0f;
    float srcY1 = 0.0f;
    float srcW = 1.0f;
    float srcH = 1.0f;

    float borderPx = 0.0f;
    float borderR = 0.95f;
    float borderG = 0.97f;
    float borderB = 1.0f;

    float shadowStrength = 0.80f;
    float shadowOffsetY = 24.0f;
    float shadowTightSigma = 15.0f;
    float shadowWideSigma = 56.0f;

    float focal = 3500.0f;
    float sinTilt = 0.0f;
    float cosTilt = 1.0f;
    float bgOpacity = 1.0f;

    float bgDim = 0.42f;
    int bgStyle = 0; // 0=AmbientBlur, 1=StudioDark, 2=WarmGradient, 3=Transparent
    int blurW = 160;
    int blurH = 90;

    int mbSamples = 1;
    int padA = 0;
    int padB = 0;
    int padC = 0;

    ShowcaseSubSample samples[kMaxMotionBlurSamples];
};

ShowcaseUniforms buildShowcaseUniforms(
    int width,
    int height,
    int srcRowFloats,
    int dstRowFloats,
    const ShowcaseParams& params
);

// Cross-platform multi-threaded CPU renderer (top-down RGBA32F input -> premultiplied top-down RGBA32F output)
cv::Mat renderShowcaseCPU(
    const cv::Mat& src_rgba32f,
    const ShowcaseParams& params
);

} // namespace simple_showcase
