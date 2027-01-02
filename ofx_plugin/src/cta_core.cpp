#include "cta_core.hpp"
#include "cta_fonts.hpp"
#include "cta_logos.hpp"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_PSD
#define STBI_NO_PIC
#define STBI_NO_PNM
#include "stb_image.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <sstream>
#include <vector>

namespace simple_cta {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kHalfPi = 1.57079633f;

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

inline float roundedBoxSDF(float px, float py, float halfW, float halfH, float r) {
    float qx = std::fabs(px) - (halfW - r);
    float qy = std::fabs(py) - (halfH - r);
    float outDist = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f));
    float inDist = std::min(std::max(qx, qy), 0.0f);
    return outDist + inDist - r;
}

inline float segmentSDF(float px, float py, float ax, float ay, float bx, float by) {
    float pax = px - ax, pay = py - ay;
    float bax = bx - ax, bay = by - ay;
    float denom = bax * bax + bay * bay;
    float h = (denom > 1e-6f) ? clamp01((pax * bax + pay * bay) / denom) : 0.0f;
    return std::hypot(pax - bax * h, pay - bay * h);
}

inline void roundedBoxPerimPos(float lx, float ly, float halfW, float halfH, float r, float& outPosPx, float& outTotalPx) {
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
        float ang = std::atan2(ly + ih, lx - iw);
        outPosPx = s1 + r * std::clamp(ang + kHalfPi, 0.0f, kHalfPi);
    } else if (lx > iw && ly > ih) {
        float ang = std::atan2(ly - ih, lx - iw);
        outPosPx = s3 + r * std::clamp(ang, 0.0f, kHalfPi);
    } else if (lx < -iw && ly > ih) {
        float ang = std::atan2(ly - ih, lx + iw);
        outPosPx = s5 + r * std::clamp(ang - kHalfPi, 0.0f, kHalfPi);
    } else if (lx < -iw && ly < -ih) {
        float ang = std::atan2(ly + ih, lx + iw);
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

inline void pointOnRoundedBoxPerim(float sPx, float halfW, float halfH, float r, float& outX, float& outY) {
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

inline void blendOverPremul(cv::Vec4f& dst, float r, float g, float b, float a) {
    a = clamp01(a);
    if (a <= 1e-5f) return;
    float invA = 1.0f - a;
    dst[0] = r * a + dst[0] * invA;
    dst[1] = g * a + dst[1] * invA;
    dst[2] = b * a + dst[2] * invA;
    dst[3] = a + dst[3] * invA;
}

inline cv::Vec4f sampleBilinearPremul(const cv::Mat& img, float sx, float sy) {
    const int W = img.cols;
    const int H = img.rows;
    if (sx < -0.5f || sy < -0.5f || sx > static_cast<float>(W) - 0.5f || sy > static_cast<float>(H) - 0.5f) {
        return cv::Vec4f(0.0f, 0.0f, 0.0f, 0.0f);
    }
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
    return (r0[x0] * (1.0f - fx) + r0[x1] * fx) * (1.0f - fy) +
           (r1[x0] * (1.0f - fx) + r1[x1] * fx) * fy;
}

inline float sampleAlpha128Bilinear(const unsigned char* mask, float sx, float sy) {
    if (!mask || sx < -0.5f || sy < -0.5f || sx > 127.5f || sy > 127.5f) return 0.0f;
    sx = std::clamp(sx, 0.0f, 127.0f);
    sy = std::clamp(sy, 0.0f, 127.0f);
    int x0 = static_cast<int>(std::floor(sx));
    int y0 = static_cast<int>(std::floor(sy));
    int x1 = std::min(x0 + 1, 127);
    int y1 = std::min(y0 + 1, 127);
    float fx = sx - x0;
    float fy = sy - y0;
    float a00 = mask[y0 * 128 + x0] * (1.0f / 255.0f);
    float a10 = mask[y0 * 128 + x1] * (1.0f / 255.0f);
    float a01 = mask[y1 * 128 + x0] * (1.0f / 255.0f);
    float a11 = mask[y1 * 128 + x1] * (1.0f / 255.0f);
    return (a00 * (1.0f - fx) + a10 * fx) * (1.0f - fy) +
           (a01 * (1.0f - fx) + a11 * fx) * fy;
}

struct FontBank {
    stbtt_fontinfo medium{};
    stbtt_fontinfo bold{};
    bool valid = false;

    FontBank() {
        bool okM = stbtt_InitFont(&medium, kRobotoMediumTTF, stbtt_GetFontOffsetForIndex(kRobotoMediumTTF, 0)) != 0;
        bool okB = stbtt_InitFont(&bold, kRobotoBoldTTF, stbtt_GetFontOffsetForIndex(kRobotoBoldTTF, 0)) != 0;
        valid = okM && okB;
    }
};

const FontBank& getFonts() {
    static FontBank bank;
    return bank;
}

std::vector<int> decodeUtf8(const std::string& s) {
    std::vector<int> cps;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        int cp = 0;
        if (c < 0x80) { cp = c; i += 1; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
            cp = ((c & 0x1F) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3F); i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
            cp = ((c & 0x0F) << 12) | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6) |
                 (static_cast<unsigned char>(s[i + 2]) & 0x3F); i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
            cp = ((c & 0x07) << 18) | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 12) |
                 ((static_cast<unsigned char>(s[i + 2]) & 0x3F) << 6) | (static_cast<unsigned char>(s[i + 3]) & 0x3F); i += 4;
        } else { i += 1; continue; }
        if (cp >= 32) cps.push_back(cp);
    }
    return cps;
}

float measureTextWidth(const stbtt_fontinfo& font, const std::vector<int>& cps, float pixelHeight) {
    if (cps.empty() || pixelHeight <= 1.0f) return 0.0f;
    float scale = stbtt_ScaleForPixelHeight(&font, pixelHeight);
    float w = 0.0f;
    for (size_t i = 0; i < cps.size(); ++i) {
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&font, cps[i], &adv, &lsb);
        w += adv * scale;
        if (i + 1 < cps.size()) w += stbtt_GetCodepointKernAdvance(&font, cps[i], cps[i + 1]) * scale;
    }
    return w;
}

void drawText(
    cv::Mat& canvas,
    const stbtt_fontinfo& font,
    const std::string& text,
    float x,
    float baselineY,
    float pixelHeight,
    float maxWidth,
    bool centerX,
    const cv::Vec3f& color,
    float opacity
) {
    if (text.empty() || opacity <= 1e-4f || pixelHeight <= 1.0f) return;
    std::vector<int> cps = decodeUtf8(text);
    if (cps.empty()) return;

    float measured = measureTextWidth(font, cps, pixelHeight);
    float effHeight = pixelHeight;
    if (maxWidth > 4.0f && measured > maxWidth) {
        effHeight = pixelHeight * (maxWidth / measured);
        measured = maxWidth;
    }

    float scale = stbtt_ScaleForPixelHeight(&font, effHeight);
    float penX = centerX ? (x - measured * 0.5f) : x;

    for (size_t i = 0; i < cps.size(); ++i) {
        int cp = cps[i];
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&font, cp, &adv, &lsb);

        float xShift = penX - std::floor(penX);
        int bw = 0, bh = 0, xoff = 0, yoff = 0;
        unsigned char* bmp = stbtt_GetCodepointBitmapSubpixel(&font, scale, scale, xShift, 0.0f, cp, &bw, &bh, &xoff, &yoff);
        if (bmp) {
            int gx0 = static_cast<int>(std::floor(penX)) + xoff;
            int gy0 = static_cast<int>(std::round(baselineY)) + yoff;
            for (int r = 0; r < bh; ++r) {
                int py = gy0 + r;
                if (py < 0 || py >= canvas.rows) continue;
                cv::Vec4f* rowPtr = canvas.ptr<cv::Vec4f>(py);
                const unsigned char* bRow = bmp + r * bw;
                for (int c = 0; c < bw; ++c) {
                    int px = gx0 + c;
                    if (px < 0 || px >= canvas.cols) continue;
                    float a = (static_cast<float>(bRow[c]) / 255.0f) * opacity;
                    if (a > 1e-4f) blendOverPremul(rowPtr[px], color[0], color[1], color[2], a);
                }
            }
            stbtt_FreeBitmap(bmp, nullptr);
        }

        penX += adv * scale;
        if (i + 1 < cps.size()) penX += stbtt_GetCodepointKernAdvance(&font, cp, cps[i + 1]) * scale;
    }
}

void drawRoundedRect(
    cv::Mat& canvas,
    float cx, float cy, float halfW, float halfH, float radius,
    const cv::Vec3f& topCol, const cv::Vec3f& botCol, float opacity,
    float innerRimAlpha = 0.0f,
    const cv::Vec3f& rimCol = cv::Vec3f(1.0f, 1.0f, 1.0f)
) {
    if (opacity <= 1e-4f || halfW <= 0.5f || halfH <= 0.5f) return;
    int x0 = std::max(0, static_cast<int>(std::floor(cx - halfW - 2.0f)));
    int x1 = std::min(canvas.cols - 1, static_cast<int>(std::ceil(cx + halfW + 2.0f)));
    int y0 = std::max(0, static_cast<int>(std::floor(cy - halfH - 2.0f)));
    int y1 = std::min(canvas.rows - 1, static_cast<int>(std::ceil(cy + halfH + 2.0f)));
    float r = std::clamp(radius, 0.0f, std::min(halfW, halfH));

    for (int y = y0; y <= y1; ++y) {
        cv::Vec4f* rowPtr = canvas.ptr<cv::Vec4f>(y);
        float ly = static_cast<float>(y) + 0.5f - cy;
        float tGrad = clamp01((ly + halfH) / std::max(1.0f, 2.0f * halfH));
        cv::Vec3f col = topCol * (1.0f - tGrad) + botCol * tGrad;
        for (int x = x0; x <= x1; ++x) {
            float lx = static_cast<float>(x) + 0.5f - cx;
            float d = roundedBoxSDF(lx, ly, halfW, halfH, r);
            float mask = 1.0f - smoothstep(-0.75f, 0.75f, d);
            if (mask > 1e-4f) {
                blendOverPremul(rowPtr[x], col[0], col[1], col[2], mask * opacity);
                if (innerRimAlpha > 1e-4f) {
                    float rimMask = smoothstep(-2.0f, -0.7f, d) * (1.0f - smoothstep(-0.6f, 0.6f, d));
                    if (rimMask > 1e-4f) {
                        blendOverPremul(rowPtr[x], rimCol[0], rimCol[1], rimCol[2], rimMask * innerRimAlpha * opacity);
                    }
                }
            }
        }
    }
}

void drawCircle(cv::Mat& canvas, float cx, float cy, float rad, const cv::Vec3f& col, float opacity) {
    if (opacity <= 1e-4f || rad <= 0.25f) return;
    int x0 = std::max(0, static_cast<int>(std::floor(cx - rad - 2.0f)));
    int x1 = std::min(canvas.cols - 1, static_cast<int>(std::ceil(cx + rad + 2.0f)));
    int y0 = std::max(0, static_cast<int>(std::floor(cy - rad - 2.0f)));
    int y1 = std::min(canvas.rows - 1, static_cast<int>(std::ceil(cy + rad + 2.0f)));
    for (int y = y0; y <= y1; ++y) {
        cv::Vec4f* rowPtr = canvas.ptr<cv::Vec4f>(y);
        float dy = static_cast<float>(y) + 0.5f - cy;
        for (int x = x0; x <= x1; ++x) {
            float dx = static_cast<float>(x) + 0.5f - cx;
            float d = std::hypot(dx, dy) - rad;
            float a = (1.0f - smoothstep(-0.75f, 0.75f, d)) * opacity;
            if (a > 1e-4f) blendOverPremul(rowPtr[x], col[0], col[1], col[2], a);
        }
    }
}

void drawCapsule(cv::Mat& canvas, float x0, float y0, float x1, float y1, float halfThick, const cv::Vec3f& col, float opacity) {
    if (opacity <= 1e-4f || halfThick <= 0.1f) return;
    int minX = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - halfThick - 2.0f)));
    int maxX = std::min(canvas.cols - 1, static_cast<int>(std::ceil(std::max(x0, x1) + halfThick + 2.0f)));
    int minY = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - halfThick - 2.0f)));
    int maxY = std::min(canvas.rows - 1, static_cast<int>(std::ceil(std::max(y0, y1) + halfThick + 2.0f)));
    for (int y = minY; y <= maxY; ++y) {
        cv::Vec4f* rowPtr = canvas.ptr<cv::Vec4f>(y);
        float py = static_cast<float>(y) + 0.5f;
        for (int x = minX; x <= maxX; ++x) {
            float px = static_cast<float>(x) + 0.5f;
            float d = segmentSDF(px, py, x0, y0, x1, y1) - halfThick;
            float a = (1.0f - smoothstep(-0.75f, 0.75f, d)) * opacity;
            if (a > 1e-4f) blendOverPremul(rowPtr[x], col[0], col[1], col[2], a);
        }
    }
}

void drawSparkle4(cv::Mat& canvas, float cx, float cy, float size, float rotRad, const cv::Vec3f& col, float opacity) {
    if (opacity <= 1e-4f || size <= 0.8f) return;
    float cs = std::cos(rotRad), sn = std::sin(rotRad);
    int x0 = std::max(0, static_cast<int>(std::floor(cx - size - 2.0f)));
    int x1 = std::min(canvas.cols - 1, static_cast<int>(std::ceil(cx + size + 2.0f)));
    int y0 = std::max(0, static_cast<int>(std::floor(cy - size - 2.0f)));
    int y1 = std::min(canvas.rows - 1, static_cast<int>(std::ceil(cy + size + 2.0f)));
    float invS = 1.0f / size;
    for (int y = y0; y <= y1; ++y) {
        cv::Vec4f* rowPtr = canvas.ptr<cv::Vec4f>(y);
        float dy = static_cast<float>(y) + 0.5f - cy;
        for (int x = x0; x <= x1; ++x) {
            float dx = static_cast<float>(x) + 0.5f - cx;
            float rx = std::fabs(dx * cs + dy * sn) * invS;
            float ry = std::fabs(-dx * sn + dy * cs) * invS;
            float v = std::pow(rx, 0.58f) + std::pow(ry, 0.58f) - 1.0f;
            float aa = 1.4f * invS;
            float a = (1.0f - smoothstep(-aa, aa, v)) * opacity;
            if (a > 1e-4f) blendOverPremul(rowPtr[x], col[0], col[1], col[2], a);
        }
    }
}

void drawAlphaLogoMask(
    cv::Mat& canvas,
    const unsigned char* mask128,
    float cx, float cy, float drawDiam,
    const cv::Vec3f& col,
    float opacity
) {
    if (!mask128 || drawDiam <= 1.0f || opacity <= 1e-4f) return;
    const float half = drawDiam * 0.5f;
    int x0 = std::max(0, static_cast<int>(std::floor(cx - half - 1.0f)));
    int x1 = std::min(canvas.cols - 1, static_cast<int>(std::ceil(cx + half + 1.0f)));
    int y0 = std::max(0, static_cast<int>(std::floor(cy - half - 1.0f)));
    int y1 = std::min(canvas.rows - 1, static_cast<int>(std::ceil(cy + half + 1.0f)));
    for (int y = y0; y <= y1; ++y) {
        cv::Vec4f* rowPtr = canvas.ptr<cv::Vec4f>(y);
        float sy = (((static_cast<float>(y) + 0.5f - (cy - half)) / drawDiam) * 128.0f) - 0.5f;
        for (int x = x0; x <= x1; ++x) {
            float sx = (((static_cast<float>(x) + 0.5f - (cx - half)) / drawDiam) * 128.0f) - 0.5f;
            float a = sampleAlpha128Bilinear(mask128, sx, sy) * opacity;
            if (a > 1e-4f) blendOverPremul(rowPtr[x], col[0], col[1], col[2], a);
        }
    }
}

void drawYouTubeLikeIcon(cv::Mat& canvas, float cx, float cy, float iconRad, float likeT, bool isDarkTheme) {
    const bool liked = (likeT >= 0.0f);
    float scale = 1.0f;
    float rotRad = 0.0f;
    if (liked) {
        if (likeT < 0.06f) {
            scale = 1.0f - 0.14f * easeOutCubic(likeT / 0.06f);
        } else if (likeT < 0.34f) {
            float u = (likeT - 0.06f) / 0.28f;
            float bounce = std::sin(u * kPi) * std::exp(-u * 1.8f);
            scale = 0.86f + 0.14f * easeOutCubic(u) + 0.30f * bounce;
            rotRad = -0.26f * std::sin(u * kPi) * (1.0f - 0.4f * u);
        }
    }

    const unsigned char* mask128 = liked ? getThumbUpFilledAlpha128() : getThumbUpOutlineAlpha128();
    const cv::Vec3f iconCol = isDarkTheme ? cv::Vec3f(0.945f, 0.945f, 0.945f) : cv::Vec3f(0.059f, 0.059f, 0.059f);
    const float drawDiam = iconRad * 2.02f * scale;
    const float half = drawDiam * 0.5f;
    const float cs = std::cos(rotRad), sn = std::sin(rotRad);
    const float bound = half * 1.42f + 2.0f;

    int x0 = std::max(0, static_cast<int>(std::floor(cx - bound)));
    int x1 = std::min(canvas.cols - 1, static_cast<int>(std::ceil(cx + bound)));
    int y0 = std::max(0, static_cast<int>(std::floor(cy - bound)));
    int y1 = std::min(canvas.rows - 1, static_cast<int>(std::ceil(cy + bound)));

    const float invDiam = 128.0f / std::max(1.0f, drawDiam);
    for (int y = y0; y <= y1; ++y) {
        cv::Vec4f* rowPtr = canvas.ptr<cv::Vec4f>(y);
        float dy = static_cast<float>(y) + 0.5f - cy;
        for (int x = x0; x <= x1; ++x) {
            float dx = static_cast<float>(x) + 0.5f - cx;
            float rx = dx * cs + dy * sn;
            float ry = -dx * sn + dy * cs;
            float sx = (rx + half) * invDiam - 0.5f;
            float sy = (ry + half) * invDiam - 0.5f;
            if (sx < -1.0f || sx > 128.0f || sy < -1.0f || sy > 128.0f) continue;
            float alpha = sampleAlpha128Bilinear(mask128, sx, sy);
            if (alpha > 1e-4f) blendOverPremul(rowPtr[x], iconCol[0], iconCol[1], iconCol[2], alpha);
        }
    }

    if (liked && likeT >= 0.02f && likeT < 0.50f) {
        float u = clamp01((likeT - 0.02f) / 0.46f);
        float expand = easeOutCubic(u);
        float fade = (1.0f - smoothstep(0.45f, 1.0f, u)) * smoothstep(0.0f, 0.12f, u);
        const cv::Vec3f redBurst(1.0f, 0.18f, 0.34f);
        const cv::Vec3f pinkBurst(1.0f, 0.46f, 0.62f);

        constexpr int kRays = 8;
        for (int i = 0; i < kRays; ++i) {
            float ang = (static_cast<float>(i) / kRays) * 2.0f * kPi + 0.22f;
            float ca = std::cos(ang), sa = std::sin(ang);
            float rInner = iconRad * (0.95f + 0.65f * expand);
            float rOuter = iconRad * (1.20f + 0.92f * expand);
            float thick = std::max(1.0f, iconRad * 0.11f * (1.0f - 0.45f * u));
            drawCapsule(canvas, cx + ca * rInner, cy + sa * rInner, cx + ca * rOuter, cy + sa * rOuter,
                        thick, (i % 2 == 0) ? redBurst : pinkBurst, fade * 0.95f);

            float dAng = ang + (kPi / kRays);
            float rDot = iconRad * (0.90f + 1.05f * expand);
            float dotR = std::max(1.2f, iconRad * 0.14f * (1.0f - 0.55f * u));
            drawCircle(canvas, cx + std::cos(dAng) * rDot, cy + std::sin(dAng) * rDot,
                       dotR, (i % 2 == 0) ? pinkBurst : redBurst, fade * 0.92f);
        }
    }
}

void drawActionSparkleBurst(
    cv::Mat& canvas,
    float pillCx, float pillCy,
    float pillHW, float pillHH,
    float actionT,
    const cv::Vec3f& primaryCol,
    const cv::Vec3f& secondaryCol
) {
    if (actionT < 0.01f || actionT >= 0.72f) return;
    float u = clamp01((actionT - 0.01f) / 0.70f);
    float expand = easeOutCubic(u);
    float fade = smoothstep(0.0f, 0.10f, u) * (1.0f - smoothstep(0.48f, 1.0f, u));
    if (fade <= 1e-4f) return;

    struct SparkSpec { float nx; float ny; float dirX; float dirY; float sz; float rot; bool alt; };
    const SparkSpec sparks[6] = {
        { -0.92f, -0.78f, -0.55f, -0.82f, 0.52f,  0.05f, false },
        {  0.90f, -0.82f,  0.58f, -0.80f, 0.58f,  0.18f, false },
        {  1.02f,  0.18f,  0.92f,  0.22f, 0.44f, -0.10f, true  },
        {  0.72f,  0.92f,  0.48f,  0.88f, 0.50f,  0.12f, false },
        { -0.76f,  0.90f, -0.45f,  0.88f, 0.46f, -0.15f, true  },
        { -1.04f, -0.05f, -0.95f, -0.12f, 0.40f,  0.08f, true  },
    };
    const float travel = pillHH * 1.15f;
    for (const auto& sp : sparks) {
        float px = pillCx + sp.nx * pillHW + sp.dirX * travel * expand;
        float py = pillCy + sp.ny * pillHH + sp.dirY * travel * expand;
        float sz = pillHH * sp.sz * (0.55f + 0.55f * std::sin(std::min(1.0f, u * 1.45f) * kPi * 0.65f)) * (1.0f - 0.35f * u);
        drawSparkle4(canvas, px, py, sz, sp.rot + u * 0.35f, sp.alt ? secondaryCol : primaryCol, fade * 0.96f);
    }

    const float dotAngles[8] = { -2.65f, -1.90f, -1.15f, -0.42f, 0.38f, 1.10f, 1.95f, 2.75f };
    for (int i = 0; i < 8; ++i) {
        float ang = dotAngles[i];
        float ca = std::cos(ang), sa = std::sin(ang);
        float px = pillCx + ca * (pillHW * 0.85f + travel * 1.18f * expand);
        float py = pillCy + sa * (pillHH * 0.90f + travel * 1.18f * expand);
        float r = std::max(1.4f, pillHH * (i % 2 == 0 ? 0.14f : 0.10f) * (1.0f - 0.5f * u));
        drawCircle(canvas, px, py, r, (i % 2 == 0) ? primaryCol : secondaryCol, fade * 0.90f);
    }
}

// Per-platform official brand colors & button labels
struct BrandSpec {
    cv::Vec3f badgeBg;
    cv::Vec3f glyphCol;
    cv::Vec3f accentCol;
    const char* idleBtn;
    const char* doneBtn;
    bool hasLike;
    bool hasActionBtn;
    bool useWhitePillIdle;
};

BrandSpec getBrandSpec(CtaTemplate tpl) {
    switch (tpl) {
        case CtaTemplate::YouTube:
            return { {1.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 0.20f}, {1.0f, 0.12f, 0.28f}, "Subscribe", "Subscribed", true, true, true };
        case CtaTemplate::XTwitter:
            return { {0.04f, 0.04f, 0.05f}, {1.0f, 1.0f, 1.0f}, {0.95f, 0.96f, 0.98f}, "Follow", "Following", false, true, true };
        case CtaTemplate::BuyMeACoffee:
            return { {1.0f, 0.867f, 0.0f}, {0.06f, 0.06f, 0.08f}, {1.0f, 0.867f, 0.0f}, "Support", "Thank You", false, true, false };
        case CtaTemplate::Discord:
            return { {0.345f, 0.396f, 0.949f}, {1.0f, 1.0f, 1.0f}, {0.345f, 0.396f, 0.949f}, "Join", "Joined", false, true, false };
        case CtaTemplate::Patreon:
            return { {0.06f, 0.06f, 0.08f}, {1.0f, 1.0f, 1.0f}, {1.0f, 0.259f, 0.302f}, "Join", "Member", false, true, false };
        case CtaTemplate::Instagram:
            return { {0.88f, 0.19f, 0.42f}, {1.0f, 1.0f, 1.0f}, {0.88f, 0.19f, 0.42f}, "Follow", "Following", false, true, false };
        case CtaTemplate::TikTok:
            return { {0.04f, 0.04f, 0.05f}, {1.0f, 1.0f, 1.0f}, {0.996f, 0.173f, 0.333f}, "Follow", "Following", false, true, false };
        case CtaTemplate::Twitch:
            return { {0.569f, 0.275f, 1.0f}, {1.0f, 1.0f, 1.0f}, {0.569f, 0.275f, 1.0f}, "Follow", "Following", false, true, false };
        case CtaTemplate::GitHub:
            return { {0.094f, 0.090f, 0.090f}, {1.0f, 1.0f, 1.0f}, {0.95f, 0.96f, 0.98f}, "Follow", "Following", false, true, true };
        case CtaTemplate::Mastodon:
            return { {0.388f, 0.392f, 1.0f}, {1.0f, 1.0f, 1.0f}, {0.388f, 0.392f, 1.0f}, "Follow", "Following", false, true, false };
        case CtaTemplate::Bluesky:
            return { {0.0f, 0.522f, 1.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.522f, 1.0f}, "Follow", "Following", false, true, false };
        case CtaTemplate::Kofi:
            return { {1.0f, 0.369f, 0.357f}, {1.0f, 1.0f, 1.0f}, {1.0f, 0.369f, 0.357f}, "Support", "Thank You", false, true, false };
        case CtaTemplate::LinkInDescription:
            return { {0.055f, 0.647f, 0.914f}, {1.0f, 1.0f, 1.0f}, {0.055f, 0.647f, 0.914f}, "", "", false, false, false };
        case CtaTemplate::UserSocial:
        default:
            return { {0.18f, 0.72f, 0.95f}, {1.0f, 1.0f, 1.0f}, {0.18f, 0.72f, 0.95f}, "Follow", "Following", false, true, false };
    }
}

void drawPlatformLogo(
    cv::Mat& canvas,
    float cx, float cy, float rad,
    CtaTemplate tpl,
    const cv::Vec3f& customAccent,
    const cv::Mat& customLogoRGBA,
    bool isDarkTheme,
    float pulseT
) {
    cv::Vec3f ringCol = isDarkTheme ? cv::Vec3f(1.0f, 1.0f, 1.0f) : cv::Vec3f(0.0f, 0.0f, 0.0f);
    drawCircle(canvas, cx, cy, rad + 1.8f, ringCol, isDarkTheme ? 0.14f : 0.10f);

    if (!customLogoRGBA.empty()) {
        cv::Vec3f backCol = isDarkTheme ? cv::Vec3f(0.14f, 0.15f, 0.19f) : cv::Vec3f(0.92f, 0.93f, 0.96f);
        drawCircle(canvas, cx, cy, rad, backCol, 1.0f);

        const int lw = customLogoRGBA.cols;
        const int lh = customLogoRGBA.rows;
        const float minDim = static_cast<float>(std::min(lw, lh));
        int x0 = std::max(0, static_cast<int>(std::floor(cx - rad - 2.0f)));
        int x1 = std::min(canvas.cols - 1, static_cast<int>(std::ceil(cx + rad + 2.0f)));
        int y0 = std::max(0, static_cast<int>(std::floor(cy - rad - 2.0f)));
        int y1 = std::min(canvas.rows - 1, static_cast<int>(std::ceil(cy + rad + 2.0f)));
        for (int y = y0; y <= y1; ++y) {
            cv::Vec4f* rowPtr = canvas.ptr<cv::Vec4f>(y);
            float dy = static_cast<float>(y) + 0.5f - cy;
            for (int x = x0; x <= x1; ++x) {
                float dx = static_cast<float>(x) + 0.5f - cx;
                float mask = 1.0f - smoothstep(-0.75f, 0.75f, std::hypot(dx, dy) - rad);
                if (mask <= 1e-4f) continue;
                float sx = (static_cast<float>(lw) * 0.5f) + (dx / (2.0f * rad)) * minDim;
                float sy = (static_cast<float>(lh) * 0.5f) + (dy / (2.0f * rad)) * minDim;
                cv::Vec4f c = sampleBilinearPremul(customLogoRGBA, sx, sy);
                float a = c[3] * mask;
                if (a > 1e-4f) {
                    float invA = 1.0f - a;
                    rowPtr[x][0] = c[0] * mask + rowPtr[x][0] * invA;
                    rowPtr[x][1] = c[1] * mask + rowPtr[x][1] * invA;
                    rowPtr[x][2] = c[2] * mask + rowPtr[x][2] * invA;
                    rowPtr[x][3] = a + rowPtr[x][3] * invA;
                }
            }
        }
        return;
    }

    if (tpl == CtaTemplate::LinkInDescription) {
        // Modern gradient circular badge tinted by Accent Color + crisp animated downward arrow!
        cv::Vec3f colA = customAccent;
        cv::Vec3f colB(
            clamp01(customAccent[0] * 0.65f + 0.22f),
            clamp01(customAccent[1] * 0.55f + 0.10f),
            clamp01(customAccent[2] * 0.85f + 0.15f)
        );
        int x0 = std::max(0, static_cast<int>(std::floor(cx - rad - 2.0f)));
        int x1 = std::min(canvas.cols - 1, static_cast<int>(std::ceil(cx + rad + 2.0f)));
        int y0 = std::max(0, static_cast<int>(std::floor(cy - rad - 2.0f)));
        int y1 = std::min(canvas.rows - 1, static_cast<int>(std::ceil(cy + rad + 2.0f)));
        for (int y = y0; y <= y1; ++y) {
            cv::Vec4f* rowPtr = canvas.ptr<cv::Vec4f>(y);
            float dy = static_cast<float>(y) + 0.5f - cy;
            for (int x = x0; x <= x1; ++x) {
                float dx = static_cast<float>(x) + 0.5f - cx;
                float a = 1.0f - smoothstep(-0.75f, 0.75f, std::hypot(dx, dy) - rad);
                if (a > 1e-4f) {
                    float g = clamp01((dx + dy) / (2.4f * rad) + 0.5f);
                    cv::Vec3f col = colA * (1.0f - g) + colB * g;
                    blendOverPremul(rowPtr[x], col[0], col[1], col[2], a);
                }
            }
        }
        float bob = (pulseT >= 0.0f) ? (std::sin(clamp01(pulseT / 0.55f) * 2.0f * kPi) * rad * 0.14f) : 0.0f;
        float th = std::max(1.8f, rad * 0.11f);
        float ay = cy + bob;
        drawCapsule(canvas, cx, ay - rad * 0.36f, cx, ay + rad * 0.32f, th, cv::Vec3f(1.0f, 1.0f, 1.0f), 1.0f);
        drawCapsule(canvas, cx - rad * 0.30f, ay + rad * 0.04f, cx, ay + rad * 0.34f, th, cv::Vec3f(1.0f, 1.0f, 1.0f), 1.0f);
        drawCapsule(canvas, cx + rad * 0.30f, ay + rad * 0.04f, cx, ay + rad * 0.34f, th, cv::Vec3f(1.0f, 1.0f, 1.0f), 1.0f);
        return;
    }

    if (tpl == CtaTemplate::UserSocial) {
        drawCircle(canvas, cx, cy, rad, customAccent, 1.0f);
        drawSparkle4(canvas, cx, cy, rad * 0.56f, 0.0f, cv::Vec3f(1.0f, 1.0f, 1.0f), 1.0f);
        return;
    }

    const BrandSpec brand = getBrandSpec(tpl);

    // Special authentic multi-color circular badge for Instagram
    if (tpl == CtaTemplate::Instagram) {
        int x0 = std::max(0, static_cast<int>(std::floor(cx - rad - 2.0f)));
        int x1 = std::min(canvas.cols - 1, static_cast<int>(std::ceil(cx + rad + 2.0f)));
        int y0 = std::max(0, static_cast<int>(std::floor(cy - rad - 2.0f)));
        int y1 = std::min(canvas.rows - 1, static_cast<int>(std::ceil(cy + rad + 2.0f)));
        for (int y = y0; y <= y1; ++y) {
            cv::Vec4f* rowPtr = canvas.ptr<cv::Vec4f>(y);
            float dy = static_cast<float>(y) + 0.5f - cy;
            for (int x = x0; x <= x1; ++x) {
                float dx = static_cast<float>(x) + 0.5f - cx;
                float a = 1.0f - smoothstep(-0.75f, 0.75f, std::hypot(dx, dy) - rad);
                if (a > 1e-4f) {
                    float t = clamp01((dx - dy) / (2.4f * rad) + 0.5f);
                    cv::Vec3f col;
                    if (t < 0.5f) {
                        float u = t * 2.0f;
                        col = cv::Vec3f(0.988f, 0.690f, 0.271f) * (1.0f - u) + cv::Vec3f(0.992f, 0.114f, 0.345f) * u;
                    } else {
                        float u = (t - 0.5f) * 2.0f;
                        col = cv::Vec3f(0.992f, 0.114f, 0.345f) * (1.0f - u) + cv::Vec3f(0.514f, 0.227f, 0.706f) * u;
                    }
                    blendOverPremul(rowPtr[x], col[0], col[1], col[2], a);
                }
            }
        }
    } else {
        drawCircle(canvas, cx, cy, rad, brand.badgeBg, 1.0f);
    }

    const unsigned char* mask128 = getSocialLogoAlpha128(static_cast<int>(tpl));
    if (!mask128) return;

    const float glyphDiam = rad * (tpl == CtaTemplate::YouTube ? 1.34f : (tpl == CtaTemplate::GitHub ? 1.50f : 1.24f));

    // Authentic 3-layer TikTok cyan + pink + white chromatic logo!
    if (tpl == CtaTemplate::TikTok) {
        const float shift = rad * 0.055f;
        drawAlphaLogoMask(canvas, mask128, cx - shift, cy - shift * 0.6f, glyphDiam, cv::Vec3f(0.145f, 0.957f, 0.933f), 0.95f);
        drawAlphaLogoMask(canvas, mask128, cx + shift, cy + shift * 0.6f, glyphDiam, cv::Vec3f(0.996f, 0.173f, 0.333f), 0.95f);
        drawAlphaLogoMask(canvas, mask128, cx, cy, glyphDiam, cv::Vec3f(1.0f, 1.0f, 1.0f), 1.0f);
    } else {
        drawAlphaLogoMask(canvas, mask128, cx, cy, glyphDiam, brand.glyphCol, 1.0f);
    }
}

cv::Mat loadCachedLogoRGBA(const std::string& path, CtaCache* cache) {
    if (path.empty()) return cv::Mat();
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return cv::Mat();
    int64_t mtime = 0;
    auto ftime = std::filesystem::last_write_time(path, ec);
    if (!ec) mtime = static_cast<int64_t>(ftime.time_since_epoch().count());

    if (cache) {
        std::lock_guard<std::mutex> lock(cache->mutex);
        if (cache->cachedLogoPath == path && cache->cachedLogoMtime == mtime && !cache->cachedLogoRGBA.empty()) {
            return cache->cachedLogoRGBA;
        }
    }

    int w = 0, h = 0, ch = 0;
    unsigned char* raw = stbi_load(path.c_str(), &w, &h, &ch, 4);
    if (!raw || w <= 0 || h <= 0) {
        if (raw) stbi_image_free(raw);
        return cv::Mat();
    }

    cv::Mat rgba(h, w, CV_32FC4);
    constexpr float inv255 = 1.0f / 255.0f;
    for (int y = 0; y < h; ++y) {
        cv::Vec4f* row = rgba.ptr<cv::Vec4f>(y);
        const unsigned char* srcRow = raw + static_cast<size_t>(y) * static_cast<size_t>(w) * 4u;
        for (int x = 0; x < w; ++x) {
            float a = srcRow[x * 4 + 3] * inv255;
            row[x] = cv::Vec4f(
                srcRow[x * 4 + 0] * inv255 * a,
                srcRow[x * 4 + 1] * inv255 * a,
                srcRow[x * 4 + 2] * inv255 * a,
                a
            );
        }
    }
    stbi_image_free(raw);

    if (cache) {
        std::lock_guard<std::mutex> lock(cache->mutex);
        cache->cachedLogoPath = path;
        cache->cachedLogoMtime = mtime;
        cache->cachedLogoRGBA = rgba;
    }
    return rgba;
}

CtaSubSample evalCtaSubSample(
    float W, float H,
    float baseCx, float baseCy,
    float cardW, float cardH,
    float cornerFrac,
    CtaEntrance entrance,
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
        case CtaEntrance::SlideUp:
            offY = invE * H * 0.22f;
            animScale = 0.94f + 0.06f * e;
            cardOp = smoothstep(0.0f, 0.42f, p);
            bOp = cardOp;
            break;
        case CtaEntrance::SlideLeft:
            offX = invE * W * 0.30f;
            animScale = 0.96f + 0.04f * e;
            cardOp = smoothstep(0.0f, 0.38f, p);
            bOp = cardOp;
            break;
        case CtaEntrance::SlideRight:
            offX = -invE * W * 0.30f;
            animScale = 0.96f + 0.04f * e;
            cardOp = smoothstep(0.0f, 0.38f, p);
            bOp = cardOp;
            break;
        case CtaEntrance::PopScale:
            animScale = 0.80f + 0.20f * easeOutBackSubtle(p);
            cardOp = smoothstep(0.0f, 0.38f, p);
            bOp = cardOp;
            break;
        case CtaEntrance::OutlineFill:
            bTrace = easeInOutCubic(clamp01(p / 0.60f));
            bOp = smoothstep(0.0f, 0.08f, p);
            cardOp = easeInOutCubic(clamp01((p - 0.60f) / 0.40f));
            break;
        case CtaEntrance::None:
        default:
            break;
    }

    CtaSubSample s;
    s.cx = baseCx + offX;
    s.cy = baseCy + offY;
    s.halfW = 0.5f * cardW * animScale;
    s.halfH = 0.5f * cardH * animScale;
    s.cornerRadius = cornerFrac * std::min(s.halfW, s.halfH) * 0.92f;
    s.cardOpacity = cardOp;
    s.borderTrace = bTrace;
    s.borderOpacity = bOp;
    return s;
}

} // namespace

CtaUniforms buildCtaUniforms(
    int frameWidth,
    int frameHeight,
    int dstRowFloats,
    const CtaParams& params
) {
    CtaUniforms u;
    u.width = frameWidth;
    u.height = frameHeight;
    u.dstRowFloats = dstRowFloats;

    const float W = static_cast<float>(std::max(1, frameWidth));
    const float H = static_cast<float>(std::max(1, frameHeight));
    const float resScale = std::max(W, H) / 1920.0f;

    const float cardW = std::clamp(params.card_width_frac, 0.24f, 0.85f) * W;
    const float cardH = 0.112f * H; // Sleek uniform single-row height across ALL templates!
    const float padPx = std::ceil(0.036f * H);

    u.texPadPx = padPx;
    u.texW = std::max(16, static_cast<int>(std::ceil(cardW + 2.0f * padPx)));
    u.texH = std::max(16, static_cast<int>(std::ceil(cardH + 2.0f * padPx)));

    const float baseHalfW = 0.5f * cardW;
    const float baseHalfH = 0.5f * cardH;
    const float marginX = 0.038f * W;
    const float marginY = 0.060f * H;

    float baseCx = W * 0.5f;
    float baseCy = H * 0.5f;
    switch (params.position) {
        case CtaPosition::BottomCenter:
            baseCx = W * 0.5f;
            baseCy = std::max(H * 0.5f, H - marginY - baseHalfH);
            break;
        case CtaPosition::TopCenter:
            baseCx = W * 0.5f;
            baseCy = std::min(H * 0.5f, marginY + baseHalfH);
            break;
        case CtaPosition::Center:
            baseCx = W * 0.5f;
            baseCy = H * 0.5f;
            break;
        case CtaPosition::TopRight:
            baseCx = std::max(W * 0.5f, W - marginX - baseHalfW);
            baseCy = std::min(H * 0.5f, marginY + baseHalfH);
            break;
        case CtaPosition::TopLeft:
            baseCx = std::min(W * 0.5f, marginX + baseHalfW);
            baseCy = std::min(H * 0.5f, marginY + baseHalfH);
            break;
        case CtaPosition::BottomRight:
            baseCx = std::max(W * 0.5f, W - marginX - baseHalfW);
            baseCy = std::max(H * 0.5f, H - marginY - baseHalfH);
            break;
        case CtaPosition::BottomLeft:
            baseCx = std::min(W * 0.5f, marginX + baseHalfW);
            baseCy = std::max(H * 0.5f, H - marginY - baseHalfH);
            break;
    }

    const float cornerFrac = clamp01(params.rounded_corners / 100.0f);
    const float p = clamp01(params.anim_progress);
    const float mb = clamp01(params.motion_blur);
    const bool isMoving =
        (params.entrance != CtaEntrance::None) &&
        (params.entrance != CtaEntrance::OutlineFill) &&
        (mb > 0.01f) && (p > 0.002f) && (p < 0.996f);

    if (isMoving) {
        u.mbSamples = kMaxMotionBlurSamples;
        const float halfShutter = 0.065f * mb;
        for (int k = 0; k < kMaxMotionBlurSamples; ++k) {
            float frac = (static_cast<float>(k) / static_cast<float>(kMaxMotionBlurSamples - 1)) * 2.0f - 1.0f;
            float pk = clamp01(p + frac * halfShutter);
            u.samples[k] = evalCtaSubSample(W, H, baseCx, baseCy, cardW, cardH, cornerFrac, params.entrance, pk);
        }
    } else {
        u.mbSamples = 1;
        u.samples[0] = evalCtaSubSample(W, H, baseCx, baseCy, cardW, cardH, cornerFrac, params.entrance, p);
    }

    u.borderPx = std::clamp(params.border_width, 0.0f, 20.0f) * std::max(0.5f, resScale);
    if (params.theme == CtaTheme::Light) {
        // Exact YouTube Light Mode white (#FFFFFF) matching the card surface
        u.borderR = 1.0f;
        u.borderG = 1.0f;
        u.borderB = 1.0f;
    } else {
        // Exact YouTube Dark Mode (#0E0E0E) matching the card surface
        constexpr float kDarkSurf = 14.0f / 255.0f;
        u.borderR = kDarkSurf;
        u.borderG = kDarkSurf;
        u.borderB = kDarkSurf;
    }

    u.shadowStrength = params.drop_shadow ? 0.80f : 0.0f;
    u.shadowOffsetY = 0.010f * H;
    u.shadowTightSigma = std::max(3.0f, 0.0066f * H);
    u.shadowWideSigma = std::max(8.0f, 0.0133f * H);
    return u;
}

cv::Mat renderCtaCardTexture(
    const CtaUniforms& u,
    const CtaParams& params,
    CtaCache* cache
) {
    const float qLike = (params.like_anim_t < 0.0f) ? -1.0f
                      : (params.like_anim_t >= 0.52f ? 1.0f : std::round(params.like_anim_t * 120.0f) / 120.0f);
    const float qAction = (params.action_anim_t < 0.0f) ? -1.0f
                        : (params.action_anim_t >= 0.74f ? 1.0f : std::round(params.action_anim_t * 120.0f) / 120.0f);

    std::ostringstream keyStream;
    keyStream << u.texW << "x" << u.texH << "|" << static_cast<int>(params.social_template)
              << "|" << static_cast<int>(params.theme) << "|" << params.title << "|" << params.subtitle
              << "|" << params.button_text << "|" << params.clicked_text
              << "|" << params.logo_path
              << "|" << std::lround(params.accent_color[0] * 255.0f) << ","
              << std::lround(params.accent_color[1] * 255.0f) << ","
              << std::lround(params.accent_color[2] * 255.0f)
              << "|" << std::lround(params.rounded_corners * 10.0f)
              << "|" << qLike << "|" << qAction;
    const std::string cardKey = keyStream.str();

    if (cache) {
        std::lock_guard<std::mutex> lock(cache->mutex);
        if (cache->cachedCardKey == cardKey && !cache->cachedCardRGBA.empty()) {
            return cache->cachedCardRGBA;
        }
    }

    cv::Mat canvas(u.texH, u.texW, CV_32FC4, cv::Scalar(0.0f, 0.0f, 0.0f, 0.0f));
    const float pad = u.texPadPx;
    const float cardW = static_cast<float>(u.texW) - 2.0f * pad;
    const float cardH = static_cast<float>(u.texH) - 2.0f * pad;
    const float cardCx = pad + cardW * 0.5f;
    const float cardCy = pad + cardH * 0.5f;
    const float halfW = cardW * 0.5f;
    const float halfH = cardH * 0.5f;
    const float cornerR = clamp01(params.rounded_corners / 100.0f) * std::min(halfW, halfH) * 0.92f;

    const BrandSpec brand = getBrandSpec(params.social_template);
    const cv::Vec3f activeAccent = params.accent_color;
    const bool isDark = (params.theme == CtaTheme::Dark);
    // Exact official YouTube Dark Mode (#0E0E0E, #F1F1F1, #AAAAAA) and Light Mode (#FFFFFF, #0F0F0F, #606060), 100% opaque
    constexpr float kDarkSurf = 14.0f / 255.0f;
    const cv::Vec3f bgCol = isDark ? cv::Vec3f(kDarkSurf, kDarkSurf, kDarkSurf) : cv::Vec3f(1.0f, 1.0f, 1.0f);
    const cv::Vec3f titleCol = isDark ? cv::Vec3f(0.945f, 0.945f, 0.945f) : cv::Vec3f(0.059f, 0.059f, 0.059f);
    const cv::Vec3f subCol = isDark ? cv::Vec3f(0.667f, 0.667f, 0.667f) : cv::Vec3f(0.376f, 0.376f, 0.376f);

    // 1. Solid 100% opaque card surface (zero bleed-through from clips underneath)
    drawRoundedRect(
        canvas, cardCx, cardCy, halfW, halfH, cornerR,
        bgCol, bgCol, 1.0f
    );

    // 2. Left circular real official logo (or custom uploaded PNG/JPG)
    const float padX = cardH * 0.24f;
    const float logoRad = cardH * 0.32f;
    const float logoCx = pad + padX + logoRad;
    cv::Mat customLogo = loadCachedLogoRGBA(params.logo_path, cache);
    drawPlatformLogo(canvas, logoCx, cardCy, logoRad, params.social_template, activeAccent, customLogo, isDark, params.action_anim_t);

    // 3. Action buttons geometry (right side — none for Link in Description)
    const float btnH = cardH * 0.42f;
    const float btnHH = btnH * 0.5f;
    const float btnGap = cardH * 0.12f;
    const float subBtnW = brand.hasActionBtn ? std::clamp(cardH * 1.28f, cardW * 0.16f, cardW * 0.28f) : 0.0f;
    const float likeBtnW = brand.hasLike ? (btnH * 1.24f) : 0.0f;

    const float subCx = pad + cardW - padX - subBtnW * 0.5f;
    const float likeCx = subCx - subBtnW * 0.5f - btnGap - likeBtnW * 0.5f;
    const float buttonsLeftEdge = brand.hasLike
        ? (likeCx - likeBtnW * 0.5f)
        : (brand.hasActionBtn ? (subCx - subBtnW * 0.5f) : (pad + cardW - padX));

    // 4. Title & Handle text
    const FontBank& fonts = getFonts();
    const float textLeft = logoCx + logoRad + cardH * 0.20f;
    const float textMaxW = std::max(24.0f, buttonsLeftEdge - textLeft - cardH * 0.16f);
    if (fonts.valid) {
        const bool hasSub = !params.subtitle.empty();
        const float titlePx = cardH * (hasSub ? 0.295f : 0.33f);
        const float subPx = cardH * 0.205f;
        const float titleBaseY = hasSub ? (cardCy - cardH * 0.04f) : (cardCy + titlePx * 0.33f);
        const float subBaseY = cardCy + cardH * 0.24f;
        drawText(canvas, fonts.bold, params.title, textLeft, titleBaseY, titlePx, textMaxW, false, titleCol, 1.0f);
        if (hasSub) {
            drawText(canvas, fonts.medium, params.subtitle, textLeft, subBaseY, subPx, textMaxW, false, subCol, 1.0f);
        }
    }

    // 5. YouTube Like button (exact YouTube chip color: #272727 dark / #F2F2F2 light)
    if (brand.hasLike) {
        const cv::Vec3f likePillCol = isDark ? cv::Vec3f(0.153f, 0.153f, 0.153f) : cv::Vec3f(0.949f, 0.949f, 0.949f);
        drawRoundedRect(canvas, likeCx, cardCy, likeBtnW * 0.5f, btnHH, btnHH, likePillCol, likePillCol, 1.0f);
        drawYouTubeLikeIcon(canvas, likeCx, cardCy, btnHH * 0.60f, params.like_anim_t, isDark);
    }

    // 6. Subscribe / Follow / Support / Join pill + authentic 4-pointed sparkle burst
    if (brand.hasActionBtn) {
        const bool clicked = (params.action_anim_t >= 0.0f);
        const float morph = clicked ? easeOutCubic(clamp01(params.action_anim_t / 0.18f)) : 0.0f;
        float btnScale = 1.0f;
        if (clicked && params.action_anim_t < 0.30f) {
            if (params.action_anim_t < 0.06f) {
                btnScale = 1.0f - 0.08f * (params.action_anim_t / 0.06f);
            } else {
                float u = (params.action_anim_t - 0.06f) / 0.24f;
                btnScale = 0.92f + 0.08f * easeOutCubic(u) + 0.05f * std::sin(u * kPi);
            }
        }

        cv::Vec3f idleBg, idleText;
        if (brand.useWhitePillIdle) {
            idleBg = isDark ? cv::Vec3f(0.945f, 0.945f, 0.945f) : cv::Vec3f(0.059f, 0.059f, 0.059f);
            idleText = isDark ? cv::Vec3f(0.059f, 0.059f, 0.059f) : cv::Vec3f(1.0f, 1.0f, 1.0f);
        } else {
            idleBg = activeAccent;
            float lum = 0.299f * idleBg[0] + 0.587f * idleBg[1] + 0.114f * idleBg[2];
            idleText = (lum > 0.60f) ? cv::Vec3f(0.059f, 0.059f, 0.059f) : cv::Vec3f(1.0f, 1.0f, 1.0f);
        }

        const cv::Vec3f doneBg = isDark ? cv::Vec3f(0.153f, 0.153f, 0.153f) : cv::Vec3f(0.949f, 0.949f, 0.949f);
        const cv::Vec3f doneText = isDark ? cv::Vec3f(0.945f, 0.945f, 0.945f) : cv::Vec3f(0.059f, 0.059f, 0.059f);
        const cv::Vec3f pillBg = idleBg * (1.0f - morph) + doneBg * morph;
        const cv::Vec3f pillTextCol = idleText * (1.0f - morph) + doneText * morph;

        const float drawHW = subBtnW * 0.5f * btnScale;
        const float drawHH = btnHH * btnScale;
        drawRoundedRect(canvas, subCx, cardCy, drawHW, drawHH, drawHH, pillBg, pillBg, 1.0f);

        if (fonts.valid) {
            std::string idleStr = !params.button_text.empty() ? params.button_text : std::string(brand.idleBtn);
            std::string doneStr = !params.clicked_text.empty() ? params.clicked_text : std::string(brand.doneBtn);
            const std::string label = clicked ? doneStr : idleStr;
            const float labelPx = drawHH * 0.94f;
            drawText(canvas, fonts.bold, label, subCx, cardCy + labelPx * 0.34f, labelPx,
                     drawHW * 1.66f, true, pillTextCol, 1.0f);
        }

        cv::Vec3f sparkPrimary = activeAccent;
        cv::Vec3f sparkSecondary(
            std::min(1.0f, sparkPrimary[0] * 0.60f + 0.40f),
            std::min(1.0f, sparkPrimary[1] * 0.60f + 0.40f),
            std::min(1.0f, sparkPrimary[2] * 0.60f + 0.40f)
        );
        drawActionSparkleBurst(canvas, subCx, cardCy, subBtnW * 0.5f, btnHH, params.action_anim_t, sparkPrimary, sparkSecondary);
    }

    if (cache) {
        std::lock_guard<std::mutex> lock(cache->mutex);
        cache->cachedCardKey = cardKey;
        cache->cachedCardRGBA = canvas;
    }
    return canvas;
}

cv::Mat renderCtaCPU(
    int W,
    int H,
    const CtaParams& params,
    CtaCache* cache
) {
    cv::Mat out(H, W, CV_32FC4, cv::Scalar(0.0f, 0.0f, 0.0f, 0.0f));
    if (W <= 0 || H <= 0) return out;

    const CtaUniforms u = buildCtaUniforms(W, H, W * 4, params);
    const cv::Mat cardTex = renderCtaCardTexture(u, params, cache);

    const float invSamples = 1.0f / static_cast<float>(std::max(1, u.mbSamples));
    const float cardBaseW = static_cast<float>(u.texW) - 2.0f * u.texPadPx;
    const float cardBaseH = static_cast<float>(u.texH) - 2.0f * u.texPadPx;

    cv::parallel_for_(cv::Range(0, H), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            cv::Vec4f* dstRow = out.ptr<cv::Vec4f>(y);
            for (int x = 0; x < W; ++x) {
                float accR = 0.0f, accG = 0.0f, accB = 0.0f, accA = 0.0f;
                for (int sIdx = 0; sIdx < u.mbSamples; ++sIdx) {
                    const CtaSubSample& ss = u.samples[sIdx];
                    if (ss.cardOpacity <= 0.001f && ss.borderOpacity <= 0.001f) continue;

                    const float lx = static_cast<float>(x) + 0.5f - ss.cx;
                    const float ly = static_cast<float>(y) + 0.5f - ss.cy;
                    const float aaW = 0.85f;

                    const float sdf = roundedBoxSDF(lx, ly, ss.halfW, ss.halfH, ss.cornerRadius);
                    const float cardMask = 1.0f - smoothstep(-aaW, aaW, sdf);
                    const float borderOuter = (u.borderPx > 0.05f)
                        ? (1.0f - smoothstep(u.borderPx - aaW, u.borderPx + aaW, sdf))
                        : cardMask;
                    const float borderMask = std::clamp(borderOuter - cardMask, 0.0f, 1.0f);

                    float drawnBorderMask = borderMask;
                    float tipBoost = 0.0f;
                    if (u.borderPx > 0.05f && ss.borderOpacity > 0.001f && ss.borderTrace < 0.999f) {
                        if (ss.borderTrace <= 0.001f) {
                            drawnBorderMask = 0.0f;
                        } else {
                            float halfB = u.borderPx * 0.5f;
                            float cHW = ss.halfW + halfB;
                            float cHH = ss.halfH + halfB;
                            float cR = ss.cornerRadius + halfB;
                            float posPx = 0.0f, totalPx = 1.0f;
                            roundedBoxPerimPos(lx, ly, cHW, cHH, cR, posPx, totalPx);
                            float headPx = ss.borderTrace * totalPx;

                            float distCurve = 1e6f;
                            if (posPx <= headPx) distCurve = std::fabs(roundedBoxSDF(lx, ly, cHW, cHH, cR));
                            float sx0 = 0.0f, sy0 = 0.0f, ex0 = 0.0f, ey0 = 0.0f;
                            pointOnRoundedBoxPerim(0.0f, cHW, cHH, cR, sx0, sy0);
                            pointOnRoundedBoxPerim(headPx, cHW, cHH, cR, ex0, ey0);
                            float distEnd = std::min(std::hypot(lx - sx0, ly - sy0), std::hypot(lx - ex0, ly - ey0));
                            distCurve = std::min(distCurve, distEnd);

                            drawnBorderMask = 1.0f - smoothstep(halfB - aaW, halfB + aaW, distCurve);
                            float tipDist = std::hypot(lx - ex0, ly - ey0);
                            tipBoost = std::exp(-(tipDist * tipDist) / std::max(4.0f, (u.borderPx * 3.0f) * (u.borderPx * 3.0f))) *
                                       (1.0f - smoothstep(0.92f, 1.0f, ss.borderTrace));
                        }
                    }

                    float shadowAlpha = 0.0f;
                    if (u.shadowStrength > 0.001f) {
                        const float sLx = lx;
                        const float sLy = ly - u.shadowOffsetY;
                        if (ss.cardOpacity > 0.001f) {
                            const float sSdf = roundedBoxSDF(sLx, sLy, ss.halfW + u.borderPx, ss.halfH + u.borderPx, ss.cornerRadius + u.borderPx);
                            const float dOut = std::max(0.0f, sSdf);
                            const float sTight = std::exp(-(dOut * dOut) / (2.0f * u.shadowTightSigma * u.shadowTightSigma));
                            const float sWide = std::exp(-(dOut * dOut) / (2.0f * u.shadowWideSigma * u.shadowWideSigma));
                            shadowAlpha = std::max(shadowAlpha, u.shadowStrength * (0.42f * sTight + 0.18f * sWide) * ss.cardOpacity);
                        }
                        if (u.borderPx > 0.05f && ss.borderOpacity > 0.001f && ss.borderTrace > 0.001f && ss.cardOpacity < 0.999f) {
                            const float halfB = u.borderPx * 0.5f;
                            const float cHW = ss.halfW + halfB;
                            const float cHH = ss.halfH + halfB;
                            const float cR = ss.cornerRadius + halfB;
                            float distCurve = std::fabs(roundedBoxSDF(sLx, sLy, cHW, cHH, cR));
                            if (ss.borderTrace < 0.999f) {
                                float sPosPx = 0.0f, sTotalPx = 1.0f;
                                roundedBoxPerimPos(sLx, sLy, cHW, cHH, cR, sPosPx, sTotalPx);
                                float headPx = ss.borderTrace * sTotalPx;
                                float sx0 = 0.0f, sy0 = 0.0f, ex0 = 0.0f, ey0 = 0.0f;
                                pointOnRoundedBoxPerim(0.0f, cHW, cHH, cR, sx0, sy0);
                                pointOnRoundedBoxPerim(headPx, cHW, cHH, cR, ex0, ey0);
                                float distEnd = std::min(std::hypot(sLx - sx0, sLy - sy0), std::hypot(sLx - ex0, sLy - ey0));
                                distCurve = (sPosPx <= headPx) ? std::min(distCurve, distEnd) : distEnd;
                            }
                            const float dStroke = std::max(0.0f, distCurve - halfB);
                            const float stTight = std::exp(-(dStroke * dStroke) / (2.0f * u.shadowTightSigma * u.shadowTightSigma));
                            const float stWide = std::exp(-(dStroke * dStroke) / (2.0f * u.shadowWideSigma * u.shadowWideSigma));
                            shadowAlpha = std::max(shadowAlpha, u.shadowStrength * (0.42f * stTight + 0.18f * stWide) * ss.borderOpacity);
                        }
                    }

                    cv::Vec4f cardSample(0.0f, 0.0f, 0.0f, 0.0f);
                    if (ss.cardOpacity > 0.001f) {
                        const float sx = u.texPadPx + ((lx / std::max(1.0f, 2.0f * ss.halfW)) + 0.5f) * cardBaseW;
                        const float sy = u.texPadPx + ((ly / std::max(1.0f, 2.0f * ss.halfH)) + 0.5f) * cardBaseH;
                        if (sx >= 0.0f && sy >= 0.0f && sx < static_cast<float>(u.texW) && sy < static_cast<float>(u.texH)) {
                            cardSample = sampleBilinearPremul(cardTex, sx, sy) * ss.cardOpacity;
                        }
                    }

                    // Pure transparent generator output: shadow -> seamless border/fill base -> cardTex
                    float r = 0.0f, g = 0.0f, b = 0.0f, a = shadowAlpha;
                    const float baseA = (u.borderPx > 0.05f)
                        ? ((ss.borderTrace >= 0.999f)
                            ? std::max(drawnBorderMask * ss.borderOpacity, borderOuter * ss.cardOpacity)
                            : (drawnBorderMask * ss.borderOpacity))
                        : 0.0f;
                    if (baseA > 0.0005f) {
                        const float br = std::min(1.0f, u.borderR + tipBoost * 0.45f);
                        const float bgC = std::min(1.0f, u.borderG + tipBoost * 0.45f);
                        const float bb = std::min(1.0f, u.borderB + tipBoost * 0.45f);
                        const float invB = 1.0f - baseA;
                        r = br * baseA + r * invB;
                        g = bgC * baseA + g * invB;
                        b = bb * baseA + b * invB;
                        a = baseA + a * invB;
                    }
                    if (cardSample[3] > 0.0005f) {
                        float invC = 1.0f - cardSample[3];
                        r = cardSample[0] + r * invC;
                        g = cardSample[1] + g * invC;
                        b = cardSample[2] + b * invC;
                        a = cardSample[3] + a * invC;
                    }

                    accR += r; accG += g; accB += b; accA += a;
                }

                dstRow[x] = cv::Vec4f(accR * invSamples, accG * invSamples, accB * invSamples, accA * invSamples);
            }
        }
    });

    return out;
}

} // namespace simple_cta
