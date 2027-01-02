#include "showcase_core.hpp"

#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>

namespace simple_showcase {

namespace {

inline float clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

inline float smoothstep(float e0, float e1, float x) {
    if (e1 <= e0) return x >= e1 ? 1.0f : 0.0f;
    float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

inline float easeOutCubic(float t) {
    t = clamp01(t);
    float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

inline float easeInOutCubic(float t) {
    t = clamp01(t);
    return (t < 0.5f) ? (4.0f * t * t * t) : (1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f);
}

inline float easeOutBackSubtle(float t) {
    t = clamp01(t);
    constexpr float c1 = 0.85f;
    constexpr float c3 = c1 + 1.0f;
    float u = t - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

inline cv::Vec4f sampleBilinear(const cv::Mat& img, float sx, float sy) {
    const int W = img.cols;
    const int H = img.rows;
    sx = std::clamp(sx, 0.0f, static_cast<float>(W - 1));
    sy = std::clamp(sy, 0.0f, static_cast<float>(H - 1));
    int x0 = static_cast<int>(std::floor(sx));
    int y0 = static_cast<int>(std::floor(sy));
    int x1 = std::min(x0 + 1, W - 1);
    int y1 = std::min(y0 + 1, H - 1);
    float fx = sx - x0;
    float fy = sy - y0;

    const cv::Vec4f* r0 = img.ptr<cv::Vec4f>(y0);
    const cv::Vec4f* r1 = img.ptr<cv::Vec4f>(y1);
    cv::Vec4f top = r0[x0] * (1.0f - fx) + r0[x1] * fx;
    cv::Vec4f bot = r1[x0] * (1.0f - fx) + r1[x1] * fx;
    return top * (1.0f - fy) + bot * fy;
}

inline float roundedBoxSDF(float px, float py, float halfW, float halfH, float r) {
    float qx = std::fabs(px) - (halfW - r);
    float qy = std::fabs(py) - (halfH - r);
    float outDist = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f));
    float inDist = std::min(std::max(qx, qy), 0.0f);
    return outDist + inDist - r;
}

// Analytical clockwise arc-length distance (in px) along rounded rectangle perimeter starting at top-left straight edge.
inline void roundedBoxPerimPos(float lx, float ly, float halfW, float halfH, float r, float& outPosPx, float& outTotalPx) {
    constexpr float kHalfPi = 1.57079633f;
    constexpr float kPi = 3.14159265f;
    float iw = std::max(0.0f, halfW - r);
    float ih = std::max(0.0f, halfH - r);
    float arc = kHalfPi * r;
    float s1 = 2.0f * iw;
    float s2 = s1 + arc;
    float s3 = s2 + 2.0f * ih;
    float s4 = s3 + arc;
    float s5 = s4 + 2.0f * iw;
    float s6 = s5 + arc;
    float s7 = s6 + 2.0f * ih;
    outTotalPx = std::max(1.0f, s7 + arc);

    if (lx > iw && ly < -ih) {
        float ang = std::atan2(ly + ih, lx - iw); // [-pi/2, 0]
        outPosPx = s1 + r * std::clamp(ang + kHalfPi, 0.0f, kHalfPi);
    } else if (lx > iw && ly > ih) {
        float ang = std::atan2(ly - ih, lx - iw); // [0, pi/2]
        outPosPx = s3 + r * std::clamp(ang, 0.0f, kHalfPi);
    } else if (lx < -iw && ly > ih) {
        float ang = std::atan2(ly - ih, lx + iw); // [pi/2, pi]
        outPosPx = s5 + r * std::clamp(ang - kHalfPi, 0.0f, kHalfPi);
    } else if (lx < -iw && ly < -ih) {
        float ang = std::atan2(ly + ih, lx + iw); // [-pi, -pi/2]
        outPosPx = s7 + r * std::clamp(ang + kPi, 0.0f, kHalfPi);
    } else {
        float distX = halfW - std::fabs(lx);
        float distY = halfH - std::fabs(ly);
        if (distY <= distX) {
            if (ly <= 0.0f) outPosPx = std::clamp(lx + iw, 0.0f, 2.0f * iw);
            else            outPosPx = s4 + std::clamp(iw - lx, 0.0f, 2.0f * iw);
        } else {
            if (lx >= 0.0f) outPosPx = s2 + std::clamp(ly + ih, 0.0f, 2.0f * ih);
            else            outPosPx = s6 + std::clamp(ih - ly, 0.0f, 2.0f * ih);
        }
    }
}

// Exact 2D point at clockwise arc-length sPx along rounded rectangle perimeter (inverse of roundedBoxPerimPos).
inline void pointOnRoundedBoxPerim(float sPx, float halfW, float halfH, float r, float& outX, float& outY) {
    constexpr float kHalfPi = 1.57079633f;
    constexpr float kPi = 3.14159265f;
    float iw = std::max(0.0f, halfW - r);
    float ih = std::max(0.0f, halfH - r);
    float arc = kHalfPi * r;
    float s1 = 2.0f * iw;
    float s2 = s1 + arc;
    float s3 = s2 + 2.0f * ih;
    float s4 = s3 + arc;
    float s5 = s4 + 2.0f * iw;
    float s6 = s5 + arc;
    float s7 = s6 + 2.0f * ih;
    float tot = std::max(1.0f, s7 + arc);
    float s = std::clamp(sPx, 0.0f, tot);

    if (s <= s1) {
        outX = -iw + s; outY = -halfH;
    } else if (s <= s2 && r > 1e-4f) {
        float a = -kHalfPi + (s - s1) / r;
        outX = iw + r * std::cos(a); outY = -ih + r * std::sin(a);
    } else if (s <= s3) {
        outX = halfW; outY = -ih + (s - s2);
    } else if (s <= s4 && r > 1e-4f) {
        float a = (s - s3) / r;
        outX = iw + r * std::cos(a); outY = ih + r * std::sin(a);
    } else if (s <= s5) {
        outX = iw - (s - s4); outY = halfH;
    } else if (s <= s6 && r > 1e-4f) {
        float a = kHalfPi + (s - s5) / r;
        outX = -iw + r * std::cos(a); outY = ih + r * std::sin(a);
    } else if (s <= s7) {
        outX = -halfW; outY = ih - (s - s6);
    } else if (r > 1e-4f) {
        float a = kPi + (s - s7) / r;
        outX = -iw + r * std::cos(a); outY = -ih + r * std::sin(a);
    } else {
        outX = -iw; outY = -halfH;
    }
}

ShowcaseSubSample evalSubSample(
    float W,
    float H,
    float baseCx,
    float baseCy,
    float srcW,
    float srcH,
    float fitZoomScale,
    float cornerFrac,
    EntranceStyle entrance,
    float p
) {
    p = clamp01(p);
    const float e = easeOutCubic(p);
    const float invE = 1.0f - e;

    float offX = 0.0f;
    float offY = 0.0f;
    float animScale = 1.0f;
    float cardOp = 1.0f;
    float bTrace = 1.0f;
    float bOp = 1.0f;

    switch (entrance) {
        case EntranceStyle::SlideUp:
            offY = invE * H * 0.28f;
            animScale = 0.94f + 0.06f * e;
            cardOp = smoothstep(0.0f, 0.42f, p);
            bOp = cardOp;
            break;
        case EntranceStyle::SlideLeft:
            offX = invE * W * 0.38f;
            animScale = 0.96f + 0.04f * e;
            cardOp = smoothstep(0.0f, 0.38f, p);
            bOp = cardOp;
            break;
        case EntranceStyle::SlideRight:
            offX = -invE * W * 0.38f;
            animScale = 0.96f + 0.04f * e;
            cardOp = smoothstep(0.0f, 0.38f, p);
            bOp = cardOp;
            break;
        case EntranceStyle::PopScale:
            animScale = 0.80f + 0.20f * easeOutBackSubtle(p);
            cardOp = smoothstep(0.0f, 0.38f, p);
            bOp = cardOp;
            break;
        case EntranceStyle::OutlineFill:
            bTrace = easeInOutCubic(clamp01(p / 0.60f));
            bOp = smoothstep(0.0f, 0.08f, p);
            cardOp = easeInOutCubic(clamp01((p - 0.60f) / 0.40f));
            break;
        case EntranceStyle::None:
        default:
            break;
    }

    ShowcaseSubSample s;
    s.cx = baseCx + offX;
    s.cy = baseCy + offY;
    s.halfW = 0.5f * srcW * fitZoomScale * animScale;
    s.halfH = 0.5f * srcH * fitZoomScale * animScale;
    s.cornerRadius = cornerFrac * std::min(s.halfW, s.halfH) * 0.36f;
    s.cardOpacity = cardOp;
    s.borderTrace = bTrace;
    s.borderOpacity = bOp;
    return s;
}

} // namespace

ShowcaseUniforms buildShowcaseUniforms(
    int width,
    int height,
    int srcRowFloats,
    int dstRowFloats,
    const ShowcaseParams& params
) {
    ShowcaseUniforms u;
    u.width = width;
    u.height = height;
    u.srcRowFloats = srcRowFloats;
    u.dstRowFloats = dstRowFloats;

    const float W = static_cast<float>(std::max(1, width));
    const float H = static_cast<float>(std::max(1, height));
    const float resScale = std::max(W, H) / 1920.0f;

    float cL = std::clamp(params.crop_left, 0.0f, 0.45f);
    float cR = std::clamp(params.crop_right, 0.0f, 0.45f);
    float cT = std::clamp(params.crop_top, 0.0f, 0.45f);
    float cB = std::clamp(params.crop_bottom, 0.0f, 0.45f);
    if (cL + cR > 0.85f) { float s = 0.85f / (cL + cR); cL *= s; cR *= s; }
    if (cT + cB > 0.85f) { float s = 0.85f / (cT + cB); cT *= s; cB *= s; }

    u.srcX1 = cL * W;
    u.srcY1 = cT * H;
    u.srcW = std::max(4.0f, (1.0f - cL - cR) * W);
    u.srcH = std::max(4.0f, (1.0f - cT - cB) * H);

    const float cardSize = std::clamp(params.card_size, 0.15f, 1.0f);
    const float fitScale = std::min((W * cardSize) / u.srcW, (H * cardSize) / u.srcH);
    const float zoomScale = 1.0f + 0.09f * clamp01(params.slow_zoom) * clamp01(params.clip_progress);
    const float fitZoomScale = fitScale * zoomScale;
    const float cornerFrac = clamp01(params.rounded_corners / 100.0f);

    // Anchor card center cleanly for Center or symmetric Corner Picture-in-Picture modes.
    // TopRightBelowYTCard adds extra top clearance (~13.5% H) so it sits cleanly below YouTube's info card pill.
    const float baseHalfW = 0.5f * u.srcW * fitScale;
    const float baseHalfH = 0.5f * u.srcH * fitScale;
    const float marginX = 0.035f * W;
    const float marginY = 0.055f * H;
    const float marginTopYT = 0.135f * H;

    float baseCx = W * 0.5f;
    float baseCy = H * 0.5f;
    switch (params.position) {
        case CardPosition::TopRight:
            baseCx = std::max(W * 0.5f, W - marginX - baseHalfW);
            baseCy = std::min(H * 0.5f, marginY + baseHalfH);
            break;
        case CardPosition::TopLeft:
            baseCx = std::min(W * 0.5f, marginX + baseHalfW);
            baseCy = std::min(H * 0.5f, marginY + baseHalfH);
            break;
        case CardPosition::BottomRight:
            baseCx = std::max(W * 0.5f, W - marginX - baseHalfW);
            baseCy = std::max(H * 0.5f, H - marginY - baseHalfH);
            break;
        case CardPosition::BottomLeft:
            baseCx = std::min(W * 0.5f, marginX + baseHalfW);
            baseCy = std::max(H * 0.5f, H - marginY - baseHalfH);
            break;
        case CardPosition::TopRightBelowYTCard:
            baseCx = std::max(W * 0.5f, W - marginX - baseHalfW);
            baseCy = std::min(H * 0.5f, marginTopYT + baseHalfH);
            break;
        case CardPosition::Center:
        default:
            break;
    }

    const float p = clamp01(params.anim_progress);
    u.bgOpacity = (params.entrance == EntranceStyle::None) ? 1.0f : smoothstep(0.0f, 0.65f, p);

    const float mb = clamp01(params.motion_blur);
    const bool isMoving =
        (params.entrance != EntranceStyle::None) &&
        (params.entrance != EntranceStyle::OutlineFill) &&
        (mb > 0.01f) && (p > 0.002f) && (p < 0.996f);

    if (isMoving) {
        u.mbSamples = kMaxMotionBlurSamples;
        const float halfShutter = 0.065f * mb;
        for (int k = 0; k < kMaxMotionBlurSamples; ++k) {
            float frac = (static_cast<float>(k) / static_cast<float>(kMaxMotionBlurSamples - 1)) * 2.0f - 1.0f;
            float pk = clamp01(p + frac * halfShutter);
            u.samples[k] = evalSubSample(W, H, baseCx, baseCy, u.srcW, u.srcH, fitZoomScale, cornerFrac, params.entrance, pk);
        }
    } else {
        u.mbSamples = 1;
        u.samples[0] = evalSubSample(W, H, baseCx, baseCy, u.srcW, u.srcH, fitZoomScale, cornerFrac, params.entrance, p);
    }

    u.borderPx = std::clamp(params.border_width, 0.0f, 20.0f) * std::max(0.5f, resScale);
    u.borderR = clamp01(params.border_color[0]);
    u.borderG = clamp01(params.border_color[1]);
    u.borderB = clamp01(params.border_color[2]);

    u.shadowStrength = clamp01(params.shadow_strength);
    u.shadowOffsetY = 0.010f * H;
    u.shadowTightSigma = std::max(3.0f, 0.0066f * H);
    u.shadowWideSigma = std::max(8.0f, 0.0133f * H);

    const float tiltRad = std::clamp(params.tilt_deg, -20.0f, 20.0f) * (3.14159265f / 180.0f);
    u.focal = 1.90f * std::max(W, H);
    u.sinTilt = std::sin(tiltRad);
    u.cosTilt = std::cos(tiltRad);

    u.bgDim = clamp01(params.bg_dim);
    u.bgStyle = static_cast<int>(params.background);

    u.blurW = 160;
    u.blurH = std::max(64, static_cast<int>(std::lround(160.0f * (H / W))));
    return u;
}

cv::Mat renderShowcaseCPU(
    const cv::Mat& src_rgba32f,
    const ShowcaseParams& params
) {
    const int H = src_rgba32f.rows;
    const int W = src_rgba32f.cols;
    cv::Mat out(H, W, CV_32FC4, cv::Scalar(0.0f, 0.0f, 0.0f, 0.0f));
    if (W <= 0 || H <= 0) return out;

    const ShowcaseUniforms u = buildShowcaseUniforms(W, H, W * 4, W * 4, params);
    if (u.samples[0].cardOpacity <= 0.001f && u.samples[0].borderOpacity <= 0.001f && u.bgOpacity <= 0.001f && u.mbSamples == 1) {
        return out;
    }

    cv::Mat blurBg;
    if (u.bgStyle == 0) {
        int rx = std::clamp(static_cast<int>(std::floor(u.srcX1)), 0, W - 1);
        int ry = std::clamp(static_cast<int>(std::floor(u.srcY1)), 0, H - 1);
        int rw = std::clamp(static_cast<int>(std::ceil(u.srcW)), 1, W - rx);
        int rh = std::clamp(static_cast<int>(std::ceil(u.srcH)), 1, H - ry);
        cv::Mat cropped = src_rgba32f(cv::Rect(rx, ry, rw, rh));
        cv::Mat small;
        cv::resize(cropped, small, cv::Size(u.blurW, u.blurH), 0, 0, cv::INTER_AREA);
        cv::GaussianBlur(small, blurBg, cv::Size(21, 21), 6.5, 6.5, cv::BORDER_REPLICATE);
        cv::GaussianBlur(blurBg, blurBg, cv::Size(21, 21), 6.5, 6.5, cv::BORDER_REPLICATE);
    }

    const float invW = 1.0f / static_cast<float>(W);
    const float invH = 1.0f / static_cast<float>(H);
    const float invSamples = 1.0f / static_cast<float>(std::max(1, u.mbSamples));

    cv::parallel_for_(cv::Range(0, H), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            cv::Vec4f* dstRow = out.ptr<cv::Vec4f>(y);
            const float ny = (static_cast<float>(y) + 0.5f) * invH;

            for (int x = 0; x < W; ++x) {
                const float nx = (static_cast<float>(x) + 0.5f) * invW;

                // 1) Background layer
                float bgR = 0.0f, bgG = 0.0f, bgB = 0.0f, bgA = 0.0f;
                if (u.bgStyle == 0) {
                    cv::Vec4f bc = sampleBilinear(
                        blurBg,
                        nx * static_cast<float>(u.blurW - 1),
                        ny * static_cast<float>(u.blurH - 1)
                    );
                    float bAlpha = std::max(0.001f, bc[3]);
                    float sr = clamp01(bc[0] / bAlpha);
                    float sg = clamp01(bc[1] / bAlpha);
                    float sb = clamp01(bc[2] / bAlpha);
                    float lum = 0.299f * sr + 0.587f * sg + 0.114f * sb;
                    sr = clamp01(lum + (sr - lum) * 1.22f);
                    sg = clamp01(lum + (sg - lum) * 1.22f);
                    sb = clamp01(lum + (sb - lum) * 1.22f);
                    float vx = (nx - 0.5f) * 2.0f;
                    float vy = (ny - 0.5f) * 2.0f;
                    float vig = 1.0f - 0.24f * clamp01(0.55f * (vx * vx + vy * vy));
                    float dimMul = (1.0f - 0.80f * u.bgDim) * vig;
                    bgA = u.bgOpacity;
                    bgR = sr * dimMul * bgA;
                    bgG = sg * dimMul * bgA;
                    bgB = sb * dimMul * bgA;
                } else if (u.bgStyle == 1) {
                    float vx = (nx - 0.5f) * 2.0f;
                    float vy = (ny - 0.5f) * 2.0f;
                    float t = clamp01(std::sqrt(vx * vx + vy * vy) * 0.72f);
                    float baseBright = 1.0f - 0.55f * u.bgDim;
                    bgA = u.bgOpacity;
                    bgR = (0.115f * (1.0f - t) + 0.042f * t) * baseBright * bgA;
                    bgG = (0.135f * (1.0f - t) + 0.052f * t) * baseBright * bgA;
                    bgB = (0.185f * (1.0f - t) + 0.078f * t) * baseBright * bgA;
                } else if (u.bgStyle == 2) {
                    // Warm Studio Gradient (subtle warm slate-amber glow -> deep midnight charcoal)
                    float vx = (nx - 0.35f) * 1.8f;
                    float vy = (ny - 0.30f) * 1.8f;
                    float t = clamp01(std::sqrt(vx * vx + vy * vy) * 0.78f);
                    float baseBright = 1.0f - 0.50f * u.bgDim;
                    bgA = u.bgOpacity;
                    bgR = (0.240f * (1.0f - t) + 0.055f * t) * baseBright * bgA;
                    bgG = (0.160f * (1.0f - t) + 0.058f * t) * baseBright * bgA;
                    bgB = (0.110f * (1.0f - t) + 0.088f * t) * baseBright * bgA;
                } else {
                    bgA = u.bgDim * u.bgOpacity;
                }

                // 2) Evaluate card + border + shadow (with multi-sample motion blur when animating!)
                float accR = 0.0f, accG = 0.0f, accB = 0.0f, accA = 0.0f;
                for (int sIdx = 0; sIdx < u.mbSamples; ++sIdx) {
                    const ShowcaseSubSample& ss = u.samples[sIdx];
                    float dx = static_cast<float>(x) + 0.5f - ss.cx;
                    float dy = static_cast<float>(y) + 0.5f - ss.cy;
                    float denom = dx * u.sinTilt + u.focal * u.cosTilt;
                    if (denom <= 1.0f || (ss.cardOpacity <= 0.001f && ss.borderOpacity <= 0.001f)) {
                        accR += bgR; accG += bgG; accB += bgB; accA += bgA;
                        continue;
                    }
                    float invDenom = u.focal / denom;
                    float lx = dx * invDenom;
                    float ly = dy * (invDenom * u.cosTilt);
                    float aaW = std::clamp(0.85f * invDenom, 0.65f, 1.8f);

                    float sdf = roundedBoxSDF(lx, ly, ss.halfW, ss.halfH, ss.cornerRadius);
                    float cardMask = 1.0f - smoothstep(-aaW, aaW, sdf);
                    float borderOuter = (u.borderPx > 0.05f)
                        ? (1.0f - smoothstep(u.borderPx - aaW, u.borderPx + aaW, sdf))
                        : cardMask;
                    float borderMask = clamp01(borderOuter - cardMask);

                    // Compute rounded-cap border mask when Outline + Fill is actively tracing
                    float drawnBorderMask = borderMask;
                    float tipBoost = 0.0f;
                    if (u.borderPx > 0.05f && ss.borderOpacity > 0.001f && ss.borderTrace < 0.999f) {
                        if (ss.borderTrace <= 0.001f) {
                            drawnBorderMask = 0.0f;
                        } else {
                            float halfB = u.borderPx * 0.5f;
                            float cHW = ss.halfW + halfB;
                            float cHH = ss.halfH + halfB;
                            float cR  = ss.cornerRadius + halfB;
                            float dCenter = roundedBoxSDF(lx, ly, cHW, cHH, cR);
                            float posPx = 0.0f, totPx = 1.0f;
                            roundedBoxPerimPos(lx, ly, cHW, cHH, cR, posPx, totPx);
                            float headPx = ss.borderTrace * totPx;
                            float dStroke = std::fabs(dCenter);
                            if (posPx > headPx) {
                                float sx0 = -std::max(0.0f, cHW - cR);
                                float sy0 = -cHH;
                                float hx = 0.0f, hy = 0.0f;
                                pointOnRoundedBoxPerim(headPx, cHW, cHH, cR, hx, hy);
                                float d0 = std::hypot(lx - sx0, ly - sy0);
                                float d1 = std::hypot(lx - hx, ly - hy);
                                dStroke = std::min(d0, d1);
                            }
                            drawnBorderMask = 1.0f - smoothstep(halfB - aaW, halfB + aaW, dStroke);
                            float dTip = posPx - headPx;
                            tipBoost = 0.28f * std::exp(-(dTip * dTip) / (2.0f * 20.0f * 20.0f));
                        }
                    } else if (u.borderPx <= 0.05f) {
                        drawnBorderMask = 0.0f;
                    }

                    float shA = 0.0f;
                    if (u.shadowStrength > 0.001f && (ss.cardOpacity > 0.001f || (u.borderPx > 0.05f && ss.borderOpacity > 0.001f && ss.borderTrace > 0.001f))) {
                        float cardShA = 0.0f;
                        if (ss.cardOpacity > 0.001f && borderOuter < 0.999f) {
                            float dSh = roundedBoxSDF(lx, ly - u.shadowOffsetY, ss.halfW, ss.halfH, ss.cornerRadius);
                            float posD = std::max(0.0f, dSh - u.borderPx);
                            float sTight = std::exp(-(posD * posD) / (2.0f * u.shadowTightSigma * u.shadowTightSigma));
                            float sWide  = std::exp(-(posD * posD) / (2.0f * u.shadowWideSigma * u.shadowWideSigma));
                            cardShA = u.shadowStrength * (0.42f * sTight + 0.18f * sWide) * (1.0f - borderOuter);
                        }
                        float stShA = 0.0f;
                        if (ss.cardOpacity < 0.999f && u.borderPx > 0.05f && ss.borderOpacity > 0.001f && ss.borderTrace > 0.001f) {
                            float halfB = u.borderPx * 0.5f;
                            float cHW = ss.halfW + halfB;
                            float cHH = ss.halfH + halfB;
                            float cR  = ss.cornerRadius + halfB;
                            float qy = ly - u.shadowOffsetY;
                            float dSt = roundedBoxSDF(lx, qy, cHW, cHH, cR);
                            float ringDist = std::max(0.0f, std::fabs(dSt) - halfB);
                            if (ringDist < u.shadowWideSigma * 4.0f) {
                                float dCurve = ringDist;
                                if (ss.borderTrace < 0.999f) {
                                    float posPx = 0.0f, totPx = 1.0f;
                                    roundedBoxPerimPos(lx, qy, cHW, cHH, cR, posPx, totPx);
                                    float headPx = ss.borderTrace * totPx;
                                    if (posPx > headPx) {
                                        float sx0 = -std::max(0.0f, cHW - cR);
                                        float sy0 = -cHH;
                                        float hx = 0.0f, hy = 0.0f;
                                        pointOnRoundedBoxPerim(headPx, cHW, cHH, cR, hx, hy);
                                        float d0 = std::hypot(lx - sx0, qy - sy0);
                                        float d1 = std::hypot(lx - hx, qy - hy);
                                        dCurve = std::max(0.0f, std::min(d0, d1) - halfB);
                                    }
                                }
                                float sTight = std::exp(-(dCurve * dCurve) / (2.0f * u.shadowTightSigma * u.shadowTightSigma));
                                float sWide  = std::exp(-(dCurve * dCurve) / (2.0f * u.shadowWideSigma * u.shadowWideSigma));
                                stShA = u.shadowStrength * ss.borderOpacity * (0.42f * sTight + 0.18f * sWide);
                            }
                        }
                        shA = stShA * (1.0f - ss.cardOpacity) + cardShA * ss.cardOpacity;
                    }

                    float invSh = 1.0f - shA;
                    float curR = bgR * invSh;
                    float curG = bgG * invSh;
                    float curB = bgB * invSh;
                    float curA = clamp01(shA + bgA * invSh);

                    if (cardMask > 0.001f || drawnBorderMask > 0.001f) {
                        float fgR = 0.0f, fgG = 0.0f, fgB = 0.0f, fgA = 0.0f;
                        if (cardMask > 0.001f && ss.cardOpacity > 0.001f) {
                            float uCoord = (lx + ss.halfW) / (2.0f * ss.halfW);
                            float vCoord = (ly + ss.halfH) / (2.0f * ss.halfH);
                            float sx = u.srcX1 + clamp01(uCoord) * (u.srcW - 1.0f);
                            float sy = u.srcY1 + clamp01(vCoord) * (u.srcH - 1.0f);
                            cv::Vec4f px = sampleBilinear(src_rgba32f, sx, sy);
                            float pa = clamp01(px[3]);
                            float maxRgb = std::max({px[0], px[1], px[2]});
                            float cr = (pa > 0.004f && maxRgb <= pa + 0.02f) ? clamp01(px[0] / pa) : clamp01(px[0]);
                            float cg = (pa > 0.004f && maxRgb <= pa + 0.02f) ? clamp01(px[1] / pa) : clamp01(px[1]);
                            float cb = (pa > 0.004f && maxRgb <= pa + 0.02f) ? clamp01(px[2] / pa) : clamp01(px[2]);
                            float ca = pa * cardMask * ss.cardOpacity;
                            fgR += cr * ca; fgG += cg * ca; fgB += cb * ca; fgA += ca;
                        }
                        if (drawnBorderMask > 0.001f && ss.borderOpacity > 0.001f) {
                            float topSheen = 0.86f + 0.14f * clamp01(0.5f - ly / (2.0f * ss.halfH));
                            float ba = drawnBorderMask * ss.borderOpacity * 0.94f;
                            float invBa = 1.0f - ba;
                            fgR = clamp01(u.borderR * topSheen + tipBoost) * ba + fgR * invBa;
                            fgG = clamp01(u.borderG * topSheen + tipBoost) * ba + fgG * invBa;
                            fgB = clamp01(u.borderB * topSheen + tipBoost) * ba + fgB * invBa;
                            fgA = clamp01(ba + fgA * invBa);
                        }
                        float invFg = 1.0f - fgA;
                        curR = fgR + curR * invFg;
                        curG = fgG + curG * invFg;
                        curB = fgB + curB * invFg;
                        curA = clamp01(fgA + curA * invFg);
                    }

                    accR += curR; accG += curG; accB += curB; accA += curA;
                }

                dstRow[x] = cv::Vec4f(accR * invSamples, accG * invSamples, accB * invSamples, accA * invSamples);
            }
        }
    });

    return out;
}

} // namespace simple_showcase
