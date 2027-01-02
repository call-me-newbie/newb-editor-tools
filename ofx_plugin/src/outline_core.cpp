#include "outline_core.hpp"

#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <queue>
#include <unordered_map>

namespace simple_outline {

namespace {

inline float clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

inline float smoothstep(float edge0, float edge1, float x) {
    if (edge1 <= edge0) return x >= edge1 ? 1.0f : 0.0f;
    float t = clamp01((x - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

inline float easeInOutCubic(float t) {
    t = clamp01(t);
    return t < 0.5f
        ? 4.0f * t * t * t
        : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f;
}

inline uint64_t fnv1aMix(uint64_t h, uint64_t v) {
    h ^= v;
    h *= 1099511628211ULL;
    return h;
}

// Extract straight RGB and clean foreground alpha, with optional automatic solid-BG removal
// and linear color unmixing / decontamination for halo-free JPG cutouts.
void extractForegroundMatte(
    const cv::Mat& src_rgba32f,
    RemoveBgMode remove_bg,
    cv::Mat& out_straight_rgb,
    cv::Mat& out_alpha
) {
    const int H = src_rgba32f.rows;
    const int W = src_rgba32f.cols;
    out_straight_rgb.create(H, W, CV_32FC3);
    out_alpha.create(H, W, CV_32FC1);

    cv::parallel_for_(cv::Range(0, H), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const cv::Vec4f* sp = src_rgba32f.ptr<cv::Vec4f>(y);
            cv::Vec3f* rp = out_straight_rgb.ptr<cv::Vec3f>(y);
            float* ap = out_alpha.ptr<float>(y);
            for (int x = 0; x < W; ++x) {
                float a = clamp01(sp[x][3]);
                ap[x] = a;
                if (a > 0.004f) {
                    float invA = 1.0f / a;
                    float r = sp[x][0];
                    float g = sp[x][1];
                    float b = sp[x][2];
                    if (std::max({r, g, b}) <= a + 0.02f) {
                        rp[x] = cv::Vec3f(clamp01(r * invA), clamp01(g * invA), clamp01(b * invA));
                    } else {
                        rp[x] = cv::Vec3f(clamp01(r), clamp01(g), clamp01(b));
                    }
                } else {
                    rp[x] = cv::Vec3f(0.0f, 0.0f, 0.0f);
                }
            }
        }
    });

    if (remove_bg == RemoveBgMode::Off) {
        return;
    }

    // Find tight bounding box of opaque pixels so letterboxed or scaled JPGs detect their true border color
    int ox1 = W, oy1 = H, ox2 = -1, oy2 = -1;
    for (int y = 0; y < H; ++y) {
        const float* ap = out_alpha.ptr<float>(y);
        for (int x = 0; x < W; ++x) {
            if (ap[x] > 0.8f) {
                if (x < ox1) ox1 = x;
                if (x > ox2) ox2 = x;
                if (y < oy1) oy1 = y;
                if (y > oy2) oy2 = y;
            }
        }
    }
    if (ox2 - ox1 < 4 || oy2 - oy1 < 4) {
        return;
    }

    // Sample opaque pixels along the 2px inner ring of the opaque bounding box
    std::vector<float> br, bg, bb;
    const int oW = ox2 - ox1 + 1;
    const int oH = oy2 - oy1 + 1;
    br.reserve(2 * (oW + oH));
    bg.reserve(2 * (oW + oH));
    bb.reserve(2 * (oW + oH));

    auto sampleBorder = [&](int x, int y) {
        if (x < 0 || x >= W || y < 0 || y >= H) return;
        if (out_alpha.at<float>(y, x) > 0.8f) {
            const cv::Vec3f& c = out_straight_rgb.at<cv::Vec3f>(y, x);
            br.push_back(c[0]);
            bg.push_back(c[1]);
            bb.push_back(c[2]);
        }
    };

    const int step = std::max(1, std::min(oW, oH) / 256);
    for (int x = ox1; x <= ox2; x += step) {
        sampleBorder(x, oy1);
        sampleBorder(x, std::min(oy2, oy1 + 1));
        sampleBorder(x, oy2);
        sampleBorder(x, std::max(oy1, oy2 - 1));
    }
    for (int y = oy1; y <= oy2; y += step) {
        sampleBorder(ox1, y);
        sampleBorder(std::min(ox2, ox1 + 1), y);
        sampleBorder(ox2, y);
        sampleBorder(std::max(ox1, ox2 - 1), y);
    }

    if (br.size() < 16) {
        return;
    }

    auto medianOf = [](std::vector<float> v) {
        size_t mid = v.size() / 2;
        std::nth_element(v.begin(), v.begin() + mid, v.end());
        return v[mid];
    };
    const cv::Vec3f bgColor(medianOf(br), medianOf(bg), medianOf(bb));

    // Estimate background compression noise floor from border samples close to bgColor
    std::vector<float> nearDists;
    nearDists.reserve(br.size());
    for (size_t i = 0; i < br.size(); ++i) {
        float dr = br[i] - bgColor[0];
        float dg = bg[i] - bgColor[1];
        float db = bb[i] - bgColor[2];
        float d = std::sqrt(dr * dr + dg * dg + db * db);
        if (d <= 0.16f) nearDists.push_back(d);
    }
    float bgNoise = 0.025f;
    if (nearDists.size() >= 8) {
        size_t p85 = static_cast<size_t>(nearDists.size() * 0.85);
        if (p85 >= nearDists.size()) p85 = nearDists.size() - 1;
        std::nth_element(nearDists.begin(), nearDists.begin() + p85, nearDists.end());
        bgNoise = std::clamp(nearDists[p85], 0.015f, 0.06f);
    }
    const float bgCoreThresh = std::clamp(std::max(0.135f, bgNoise * 2.8f + 0.06f), 0.135f, 0.22f);

    cv::Mat distMap(H, W, CV_32FC1);
    cv::parallel_for_(cv::Range(0, H), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const cv::Vec3f* rp = out_straight_rgb.ptr<cv::Vec3f>(y);
            const float* ap = out_alpha.ptr<float>(y);
            float* dp = distMap.ptr<float>(y);
            for (int x = 0; x < W; ++x) {
                if (ap[x] < 0.05f) {
                    dp[x] = 0.0f;
                } else {
                    float dr = rp[x][0] - bgColor[0];
                    float dg = rp[x][1] - bgColor[1];
                    float db = rp[x][2] - bgColor[2];
                    dp[x] = std::sqrt(dr * dr + dg * dg + db * db);
                }
            }
        }
    });

    cv::Mat isBg(H, W, CV_8UC1, cv::Scalar(0));
    if (remove_bg == RemoveBgMode::AllMatching) {
        // Global color removal: punches out outer background AND enclosed letter gaps (P, B, a, O, e)
        cv::parallel_for_(cv::Range(0, H), [&](const cv::Range& range) {
            for (int y = range.start; y < range.end; ++y) {
                const float* dp = distMap.ptr<float>(y);
                uint8_t* bp = isBg.ptr<uint8_t>(y);
                for (int x = 0; x < W; ++x) {
                    if (dp[x] <= bgCoreThresh) {
                        bp[x] = 255;
                    }
                }
            }
        });
    } else {
        // Border-seeded BFS flood fill: removes outer background while keeping enclosed inner shapes intact
        std::queue<cv::Point> q;
        auto trySeed = [&](int x, int y) {
            if (x < 0 || x >= W || y < 0 || y >= H) return;
            if (isBg.at<uint8_t>(y, x) == 0 && distMap.at<float>(y, x) <= bgCoreThresh) {
                isBg.at<uint8_t>(y, x) = 255;
                q.push(cv::Point(x, y));
            }
        };
        for (int x = 0; x < W; ++x) {
            trySeed(x, 0);
            trySeed(x, H - 1);
        }
        for (int y = 0; y < H; ++y) {
            trySeed(0, y);
            trySeed(W - 1, y);
        }
        for (int x = ox1; x <= ox2; ++x) {
            trySeed(x, oy1);
            trySeed(x, oy2);
        }
        for (int y = oy1; y <= oy2; ++y) {
            trySeed(ox1, y);
            trySeed(ox2, y);
        }

        const int dx[4] = {-1, 1, 0, 0};
        const int dy[4] = {0, 0, -1, 1};
        while (!q.empty()) {
            cv::Point p = q.front();
            q.pop();
            for (int k = 0; k < 4; ++k) {
                int nx = p.x + dx[k];
                int ny = p.y + dy[k];
                if (nx >= 0 && nx < W && ny >= 0 && ny < H && isBg.at<uint8_t>(ny, nx) == 0) {
                    if (distMap.at<float>(ny, nx) <= bgCoreThresh) {
                        isBg.at<uint8_t>(ny, nx) = 255;
                        q.push(cv::Point(nx, ny));
                    }
                }
            }
        }
    }

    // Remove tiny low-contrast JPEG ringing speckles floating in removed background
    // (preserves real tiny high-contrast dots like periods, i-dots, and fine sketch lines)
    {
        cv::Mat fgTmp(H, W, CV_8UC1);
        cv::parallel_for_(cv::Range(0, H), [&](const cv::Range& range) {
            for (int y = range.start; y < range.end; ++y) {
                const uint8_t* bp = isBg.ptr<uint8_t>(y);
                uint8_t* fp = fgTmp.ptr<uint8_t>(y);
                for (int x = 0; x < W; ++x) {
                    fp[x] = (bp[x] == 0) ? 255 : 0;
                }
            }
        });

        cv::Mat lbl, stats, cents;
        int nCC = cv::connectedComponentsWithStats(fgTmp, lbl, stats, cents, 8, CV_32S);
        const float resScale = static_cast<float>(std::max(W, H)) / 1080.0f;
        const int maxSpeckArea = std::max(24, static_cast<int>(std::lround(48.0f * resScale * resScale)));
        std::vector<float> compMaxDist(nCC, 0.0f);
        std::vector<uint8_t> killComp(nCC, 0);

        for (int c = 1; c < nCC; ++c) {
            int area = stats.at<int>(c, cv::CC_STAT_AREA);
            if (area > maxSpeckArea) continue;
            int x0 = stats.at<int>(c, cv::CC_STAT_LEFT);
            int y0 = stats.at<int>(c, cv::CC_STAT_TOP);
            int cw = stats.at<int>(c, cv::CC_STAT_WIDTH);
            int ch = stats.at<int>(c, cv::CC_STAT_HEIGHT);
            float maxD = 0.0f;
            for (int y = y0; y < y0 + ch; ++y) {
                const int* lp = lbl.ptr<int>(y);
                const float* dp = distMap.ptr<float>(y);
                for (int x = x0; x < x0 + cw; ++x) {
                    if (lp[x] == c && dp[x] > maxD) maxD = dp[x];
                }
            }
            // Kill tiny specks that are either low-contrast JPEG ringing (< 0.42) or 1-4px micro dust
            if (maxD < 0.42f || area <= 4) {
                killComp[c] = 1;
            }
        }

        cv::parallel_for_(cv::Range(0, H), [&](const cv::Range& range) {
            for (int y = range.start; y < range.end; ++y) {
                const int* lp = lbl.ptr<int>(y);
                uint8_t* bp = isBg.ptr<uint8_t>(y);
                for (int x = 0; x < W; ++x) {
                    int c = lp[x];
                    if (c > 0 && killComp[c]) {
                        bp[x] = 255;
                    }
                }
            }
        });
    }

    // Adaptive edge transition band so both native and Resolve-upscaled JPGs get clean halo removal
    const int bandR = std::clamp(static_cast<int>(std::lround(3.5f * std::max(W, H) / 1080.0f)), 3, 7);
    cv::Mat bgDilated;
    cv::dilate(
        isBg, bgDilated,
        cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(2 * bandR + 1, 2 * bandR + 1))
    );

    // Precompute compact neighborhood offsets for directional pure-foreground lookup
    const int searchR = bandR + 2;
    const int stepN = (searchR <= 4) ? 1 : 2;
    std::vector<cv::Point> offsets;
    offsets.reserve(64);
    for (int dy = -searchR; dy <= searchR; dy += stepN) {
        for (int dx = -searchR; dx <= searchR; dx += stepN) {
            if (dx * dx + dy * dy <= searchR * searchR) {
                offsets.emplace_back(dx, dy);
            }
        }
    }
    if (stepN > 1) {
        // Also ensure immediate 8-neighbors are always checked for thin 1-2px lines
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx != 0 || dy != 0) offsets.emplace_back(dx, dy);
            }
        }
    }

    // Snapshot original RGB so parallel workers read unmodified neighbors while writing clean RGB
    cv::Mat srcRgbCopy = out_straight_rgb.clone();

    cv::parallel_for_(cv::Range(0, H), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const uint8_t* bp = isBg.ptr<uint8_t>(y);
            const uint8_t* dpMask = bgDilated.ptr<uint8_t>(y);
            const float* dRow = distMap.ptr<float>(y);
            const cv::Vec3f* srcRow = srcRgbCopy.ptr<cv::Vec3f>(y);
            cv::Vec3f* dstRgb = out_straight_rgb.ptr<cv::Vec3f>(y);
            float* ap = out_alpha.ptr<float>(y);

            for (int x = 0; x < W; ++x) {
                if (bp[x] != 0) {
                    ap[x] = 0.0f;
                    dstRgb[x] = cv::Vec3f(0.0f, 0.0f, 0.0f);
                    continue;
                }
                if (dpMask[x] == 0 && !(remove_bg == RemoveBgMode::AllMatching && dRow[x] < 0.28f)) {
                    continue;
                }

                // Pixel is in the anti-aliased transition band next to removed background
                const cv::Vec3f& c = srcRow[x];
                const float cDist = dRow[x];
                if (cDist <= bgCoreThresh) {
                    ap[x] = 0.0f;
                    dstRgb[x] = cv::Vec3f(0.0f, 0.0f, 0.0f);
                    continue;
                }

                const cv::Vec3f vC = c - bgColor;
                const float invCDist = 1.0f / cDist;
                const cv::Vec3f dirC = vC * invCDist;

                // Find purest nearby foreground pixel F along matching color direction (C - B)
                cv::Vec3f bestF = c;
                float bestScore = cDist;
                for (const auto& off : offsets) {
                    int nx = x + off.x;
                    int ny = y + off.y;
                    if (nx < 0 || nx >= W || ny < 0 || ny >= H) continue;
                    if (isBg.at<uint8_t>(ny, nx) != 0) continue;
                    float nd = distMap.at<float>(ny, nx);
                    if (nd <= cDist * 0.95f) continue;

                    const cv::Vec3f& np = srcRgbCopy.at<cv::Vec3f>(ny, nx);
                    cv::Vec3f vN = np - bgColor;
                    float cosSim = (vN[0] * dirC[0] + vN[1] * dirC[1] + vN[2] * dirC[2]) / nd;
                    if (cosSim <= 0.35f) continue;
                    float c2 = cosSim * cosSim;
                    float score = nd * c2 * c2;
                    if (score > bestScore) {
                        bestScore = score;
                        bestF = np;
                    }
                }

                const cv::Vec3f vF = bestF - bgColor;
                const float fLen2 = vF[0] * vF[0] + vF[1] * vF[1] + vF[2] * vF[2];
                const float fLen = std::sqrt(fLen2);
                if (fLen < 0.08f) {
                    ap[x] = 0.0f;
                    dstRgb[x] = cv::Vec3f(0.0f, 0.0f, 0.0f);
                    continue;
                }

                // Linear unmixing alpha: C = alpha * F + (1 - alpha) * B
                float alphaRaw = clamp01((vC[0] * vF[0] + vC[1] * vF[1] + vC[2] * vF[2]) / fLen2);
                // Guard against faint near-background ringing pixels that have no real foreground nearby
                if (fLen < 0.30f && cDist < bgCoreThresh * 2.2f) {
                    alphaRaw *= smoothstep(bgCoreThresh, bgCoreThresh * 2.2f, cDist);
                }
                float lo = std::min(0.32f, bgCoreThresh / std::max(fLen, 0.25f));
                float hi = 0.90f;
                float newA = clamp01((alphaRaw - lo) / std::max(0.10f, hi - lo));

                if (newA <= 0.004f) {
                    ap[x] = 0.0f;
                    dstRgb[x] = cv::Vec3f(0.0f, 0.0f, 0.0f);
                } else if (newA < 0.995f) {
                    // Color decontamination: remove bgColor bleed from anti-aliased edge pixels
                    float denom = std::max(newA, 0.22f);
                    cv::Vec3f unmixed(
                        clamp01((c[0] - bgColor[0] * (1.0f - newA)) / denom),
                        clamp01((c[1] - bgColor[1] * (1.0f - newA)) / denom),
                        clamp01((c[2] - bgColor[2] * (1.0f - newA)) / denom)
                    );
                    float w = smoothstep(0.25f, 0.80f, newA);
                    dstRgb[x] = bestF * (1.0f - w) + unmixed * w;
                    ap[x] *= newA;
                }
            }
        }
    });
}

// Corner-preserving Chaikin smoothing; skips subdivision on very dense sketches to keep vertex count fast
std::vector<cv::Point2f> smoothClosedContour(
    const std::vector<cv::Point>& rawPts,
    double approxEps,
    int chaikinPasses
) {
    if (rawPts.size() < 3) return {};

    std::vector<cv::Point2f> pts;
    pts.reserve(rawPts.size());
    for (const auto& p : rawPts) {
        pts.emplace_back(static_cast<float>(p.x), static_cast<float>(p.y));
    }

    std::vector<cv::Point2f> cur;
    cv::approxPolyDP(pts, cur, approxEps, true);
    if (cur.size() < 3) {
        cur = pts;
    }

    for (int iter = 0; iter < chaikinPasses; ++iter) {
        const size_t n = cur.size();
        if (n < 3 || n > 1024) break;
        std::vector<cv::Point2f> next;
        next.reserve(n * 2);

        for (size_t i = 0; i < n; ++i) {
            const cv::Point2f& pPrev = cur[(i + n - 1) % n];
            const cv::Point2f& pCurr = cur[i];
            const cv::Point2f& pNext = cur[(i + 1) % n];

            cv::Point2f v1 = pPrev - pCurr;
            cv::Point2f v2 = pNext - pCurr;
            float l1 = std::hypot(v1.x, v1.y);
            float l2 = std::hypot(v2.x, v2.y);

            bool isSharpCorner = false;
            if (l1 > 1e-4f && l2 > 1e-4f) {
                float cosAngle = (v1.x * v2.x + v1.y * v2.y) / (l1 * l2);
                if (cosAngle > -0.50f) {
                    isSharpCorner = true;
                }
            }

            if (isSharpCorner) {
                next.push_back(pCurr);
            } else {
                next.push_back(0.75f * pCurr + 0.25f * pPrev);
                next.push_back(0.75f * pCurr + 0.25f * pNext);
            }
        }
        cur.swap(next);
    }

    if (!cur.empty()) {
        cur.push_back(cur.front());
    }
    return cur;
}

void finalizeContourGeometry(TracedContour& tc) {
    const size_t n = tc.points.size();
    tc.cum_lengths.resize(n, 0.0f);
    tc.shift4_pts.resize(n);
    float acc = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        tc.shift4_pts[i] = cv::Point(
            static_cast<int>(std::lround(tc.points[i].x * 16.0f)),
            static_cast<int>(std::lround(tc.points[i].y * 16.0f))
        );
        if (i > 0) {
            acc += std::hypot(
                tc.points[i].x - tc.points[i - 1].x,
                tc.points[i].y - tc.points[i - 1].y
            );
            tc.cum_lengths[i] = acc;
        }
    }
    tc.total_length = acc;
}

cv::Vec3f sampleContourColor(
    const std::vector<cv::Point>& rawPts,
    const cv::Mat& roi_rgb,
    const cv::Mat& roi_alpha
) {
    const int H = roi_rgb.rows;
    const int W = roi_rgb.cols;
    std::vector<float> rs, gs, bs;
    const size_t n = rawPts.size();
    const size_t stride = std::max<size_t>(1, n / 32);

    auto trySample = [&](int x, int y) {
        if (x < 0 || x >= W || y < 0 || y >= H) return;
        if (roi_alpha.at<float>(y, x) < 0.75f) return;
        const cv::Vec3f& c = roi_rgb.at<cv::Vec3f>(y, x);
        rs.push_back(c[0]);
        gs.push_back(c[1]);
        bs.push_back(c[2]);
    };

    for (size_t i = 0; i < n; i += stride) {
        const cv::Point& pPrev = rawPts[(i + n - 1) % n];
        const cv::Point& pCurr = rawPts[i];
        const cv::Point& pNext = rawPts[(i + 1) % n];
        float tx = static_cast<float>(pNext.x - pPrev.x);
        float ty = static_cast<float>(pNext.y - pPrev.y);
        float len = std::hypot(tx, ty);
        if (len < 1e-3f) {
            trySample(pCurr.x, pCurr.y);
            continue;
        }
        float nx = -ty / len;
        float ny = tx / len;
        for (float d : {3.0f, -3.0f, 5.0f, -5.0f}) {
            int sx = static_cast<int>(std::lround(pCurr.x + nx * d));
            int sy = static_cast<int>(std::lround(pCurr.y + ny * d));
            trySample(sx, sy);
        }
    }

    if (rs.empty()) {
        for (size_t i = 0; i < n; i += stride) {
            int x = std::clamp(rawPts[i].x, 0, W - 1);
            int y = std::clamp(rawPts[i].y, 0, H - 1);
            const cv::Vec3f& c = roi_rgb.at<cv::Vec3f>(y, x);
            rs.push_back(c[0]);
            gs.push_back(c[1]);
            bs.push_back(c[2]);
        }
    }
    if (rs.empty()) return cv::Vec3f(1.0f, 1.0f, 1.0f);

    auto med = [](std::vector<float>& v) {
        size_t m = v.size() / 2;
        std::nth_element(v.begin(), v.begin() + m, v.end());
        return v[m];
    };
    return cv::Vec3f(med(rs), med(gs), med(bs));
}

void assignReadingOrder(std::vector<cv::Rect>& groupBboxes, std::vector<float>& outOrder) {
    const int n = static_cast<int>(groupBboxes.size());
    outOrder.assign(n, 0.0f);
    if (n <= 1) return;

    std::vector<int> heights;
    heights.reserve(n);
    for (const auto& r : groupBboxes) heights.push_back(r.height);
    std::nth_element(heights.begin(), heights.begin() + heights.size() / 2, heights.end());
    float medianH = static_cast<float>(std::max(16, heights[heights.size() / 2]));

    std::vector<int> idx(n);
    for (int i = 0; i < n; ++i) idx[i] = i;

    std::sort(idx.begin(), idx.end(), [&](int a, int b) {
        float ya = groupBboxes[a].y + 0.5f * groupBboxes[a].height;
        float yb = groupBboxes[b].y + 0.5f * groupBboxes[b].height;
        return ya < yb;
    });

    std::vector<std::vector<int>> lines;
    std::vector<float> lineCenterY;
    for (int id : idx) {
        float yc = groupBboxes[id].y + 0.5f * groupBboxes[id].height;
        bool placed = false;
        for (size_t li = 0; li < lines.size(); ++li) {
            if (std::abs(yc - lineCenterY[li]) <= medianH * 0.65f) {
                lines[li].push_back(id);
                lineCenterY[li] = (lineCenterY[li] * (lines[li].size() - 1) + yc) / lines[li].size();
                placed = true;
                break;
            }
        }
        if (!placed) {
            lines.push_back({id});
            lineCenterY.push_back(yc);
        }
    }

    std::vector<int> finalOrder;
    finalOrder.reserve(n);
    for (auto& line : lines) {
        std::sort(line.begin(), line.end(), [&](int a, int b) {
            if (groupBboxes[a].x != groupBboxes[b].x) return groupBboxes[a].x < groupBboxes[b].x;
            return groupBboxes[a].y < groupBboxes[b].y;
        });
        for (int id : line) finalOrder.push_back(id);
    }

    for (int rank = 0; rank < n; ++rank) {
        outOrder[finalOrder[rank]] = static_cast<float>(rank) / static_cast<float>(n - 1);
    }
}

bool buildPartialPolylineShift4(
    const TracedContour& tc,
    float drawFrac,
    std::vector<cv::Point>& outPoly,
    cv::Rect& outPixelBox
) {
    if (drawFrac <= 0.001f || tc.points.size() < 2) return false;

    const float targetLen = clamp01(drawFrac) * tc.total_length;
    outPoly.clear();
    outPoly.reserve(tc.points.size() + 1);

    int minX = std::numeric_limits<int>::max();
    int minY = std::numeric_limits<int>::max();
    int maxX = std::numeric_limits<int>::min();
    int maxY = std::numeric_limits<int>::min();

    auto updateBox = [&](int sx, int sy) {
        int px = sx >> 4;
        int py = sy >> 4;
        if (px < minX) minX = px;
        if (py < minY) minY = py;
        if (px > maxX) maxX = px;
        if (py > maxY) maxY = py;
    };

    outPoly.push_back(tc.shift4_pts[0]);
    updateBox(tc.shift4_pts[0].x, tc.shift4_pts[0].y);

    for (size_t i = 1; i < tc.points.size(); ++i) {
        if (tc.cum_lengths[i] <= targetLen) {
            const cv::Point& sp = tc.shift4_pts[i];
            outPoly.push_back(sp);
            updateBox(sp.x, sp.y);
        } else {
            float segLen = tc.cum_lengths[i] - tc.cum_lengths[i - 1];
            if (segLen > 1e-5f) {
                float frac = clamp01((targetLen - tc.cum_lengths[i - 1]) / segLen);
                float ix = tc.points[i - 1].x + frac * (tc.points[i].x - tc.points[i - 1].x);
                float iy = tc.points[i - 1].y + frac * (tc.points[i].y - tc.points[i - 1].y);
                int sx = static_cast<int>(std::lround(ix * 16.0f));
                int sy = static_cast<int>(std::lround(iy * 16.0f));
                outPoly.emplace_back(sx, sy);
                updateBox(sx, sy);
            }
            break;
        }
    }

    if (outPoly.size() < 2) return false;
    outPixelBox = cv::Rect(minX, minY, (maxX - minX) + 2, (maxY - minY) + 2);
    return true;
}

} // namespace

std::shared_ptr<const CachedAnalysis> OutlineCache::tryGet(uint64_t hash, int w, int h, RemoveBgMode remove_bg) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (entry_ && entry_->hash == hash && entry_->width == w && entry_->height == h && entry_->remove_bg == remove_bg) {
        return entry_;
    }
    return nullptr;
}

void OutlineCache::store(std::shared_ptr<const CachedAnalysis> analysis) {
    std::lock_guard<std::mutex> lock(mutex_);
    entry_ = std::move(analysis);
}

void OutlineCache::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    entry_.reset();
}

uint64_t hashFrameRGBA32F(const cv::Mat& rgba32f) {
    uint64_t h = 14695981039346656037ULL;
    h = fnv1aMix(h, static_cast<uint64_t>(rgba32f.cols));
    h = fnv1aMix(h, static_cast<uint64_t>(rgba32f.rows));
    const int stepY = std::max(1, rgba32f.rows / 32);
    const int stepX = std::max(1, rgba32f.cols / 32);
    for (int y = 0; y < rgba32f.rows; y += stepY) {
        const cv::Vec4f* row = rgba32f.ptr<cv::Vec4f>(y);
        for (int x = 0; x < rgba32f.cols; x += stepX) {
            uint64_t q =
                (static_cast<uint64_t>(clamp01(row[x][0]) * 255.0f) << 0) |
                (static_cast<uint64_t>(clamp01(row[x][1]) * 255.0f) << 8) |
                (static_cast<uint64_t>(clamp01(row[x][2]) * 255.0f) << 16) |
                (static_cast<uint64_t>(clamp01(row[x][3]) * 255.0f) << 24);
            h = fnv1aMix(h, q);
        }
    }
    return h;
}

std::shared_ptr<const CachedAnalysis> analyzeFrameToCache(
    const cv::Mat& src_rgba32f,
    uint64_t hash,
    RemoveBgMode remove_bg
) {
    auto resPtr = std::make_shared<CachedAnalysis>();
    CachedAnalysis& res = *resPtr;
    res.hash = hash;
    res.width = src_rgba32f.cols;
    res.height = src_rgba32f.rows;
    res.remove_bg = remove_bg;

    cv::Mat fullRgb, fullAlpha;
    extractForegroundMatte(src_rgba32f, remove_bg, fullRgb, fullAlpha);

    cv::Mat fgBinFull(res.height, res.width, CV_8UC1);
    cv::parallel_for_(cv::Range(0, res.height), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const float* ap = fullAlpha.ptr<float>(y);
            uint8_t* bp = fgBinFull.ptr<uint8_t>(y);
            for (int x = 0; x < res.width; ++x) {
                bp[x] = ap[x] > 0.25f ? 255 : 0;
            }
        }
    });

    cv::Rect tight = cv::boundingRect(fgBinFull);
    if (tight.width < 4 || tight.height < 4) {
        return resPtr;
    }

    const int pad = std::max(36, static_cast<int>(std::lround(36.0f * (static_cast<float>(std::max(res.width, res.height)) / 1920.0f))));
    int rx1 = std::max(0, tight.x - pad);
    int ry1 = std::max(0, tight.y - pad);
    int rx2 = std::min(res.width, tight.x + tight.width + pad);
    int ry2 = std::min(res.height, tight.y + tight.height + pad);
    res.roi = cv::Rect(rx1, ry1, rx2 - rx1, ry2 - ry1);

    res.roi_straight_rgb = fullRgb(res.roi).clone();
    res.roi_alpha = fullAlpha(res.roi).clone();
    cv::Mat fgBin = fgBinFull(res.roi).clone();

    const int rH = res.roi.height;
    const int rW = res.roi.width;

    // Precompute soft drop shadow for the fully filled state ONCE per unique image
    {
        const float resScale = std::max(0.5f, static_cast<float>(std::max(res.width, res.height)) / 1920.0f);
        const int shOffX = std::max(1, static_cast<int>(std::lround(3.0f * resScale)));
        const int shOffY = std::max(2, static_cast<int>(std::lround(6.0f * resScale)));
        const float shSigma = std::max(2.5f, 5.5f * resScale);
        const int shRad = std::max(6, static_cast<int>(std::ceil(shSigma * 3.0f)));
        const int kSize = (shRad * 2) | 1;

        cv::Mat alphaU8(rH, rW, CV_8UC1);
        for (int y = 0; y < rH; ++y) {
            const float* aRow = res.roi_alpha.ptr<float>(y);
            uint8_t* uRow = alphaU8.ptr<uint8_t>(y);
            for (int x = 0; x < rW; ++x) {
                uRow[x] = static_cast<uint8_t>(clamp01(aRow[x]) * 255.0f + 0.5f);
            }
        }
        cv::Mat blurred;
        cv::GaussianBlur(alphaU8, blurred, cv::Size(kSize, kSize), shSigma, shSigma, cv::BORDER_CONSTANT);
        res.roi_full_shadow = cv::Mat::zeros(rH, rW, CV_8UC1);
        constexpr float kShadowOpacity = 0.50f;
        for (int y = shOffY; y < rH; ++y) {
            const uint8_t* srcRow = blurred.ptr<uint8_t>(y - shOffY);
            uint8_t* dstRow = res.roi_full_shadow.ptr<uint8_t>(y);
            for (int x = shOffX; x < rW; ++x) {
                dstRow[x] = static_cast<uint8_t>(srcRow[x - shOffX] * kShadowOpacity + 0.5f);
            }
        }
    }

    cv::Mat ccLabels, ccStats, ccCentroids;
    int numCC = cv::connectedComponentsWithStats(fgBin, ccLabels, ccStats, ccCentroids, 8, CV_32S);

    res.roi_group_map.create(rH, rW, CV_16SC1);
    res.roi_group_map.setTo(-1);

    std::vector<int> ccToGroup(numCC, -1);
    std::vector<cv::Rect> groupBboxes;
    for (int c = 1; c < numCC; ++c) {
        int area = ccStats.at<int>(c, cv::CC_STAT_AREA);
        if (area < 12) continue;
        int gid = static_cast<int>(groupBboxes.size());
        ccToGroup[c] = gid;
        groupBboxes.emplace_back(
            ccStats.at<int>(c, cv::CC_STAT_LEFT) + res.roi.x,
            ccStats.at<int>(c, cv::CC_STAT_TOP) + res.roi.y,
            ccStats.at<int>(c, cv::CC_STAT_WIDTH),
            ccStats.at<int>(c, cv::CC_STAT_HEIGHT)
        );
    }

    for (int y = 0; y < rH; ++y) {
        const int* lp = ccLabels.ptr<int>(y);
        int16_t* gp = res.roi_group_map.ptr<int16_t>(y);
        for (int x = 0; x < rW; ++x) {
            int c = lp[x];
            if (c > 0 && ccToGroup[c] >= 0) {
                gp[x] = static_cast<int16_t>(ccToGroup[c]);
            }
        }
    }

    // Dilate group IDs by 3px into anti-aliased fringe pixels
    if (!groupBboxes.empty()) {
        cv::Mat expanded = res.roi_group_map.clone();
        for (int pass = 0; pass < 3; ++pass) {
            cv::Mat next = expanded.clone();
            for (int y = 1; y < rH - 1; ++y) {
                const int16_t* prevRow = expanded.ptr<int16_t>(y - 1);
                const int16_t* curRow = expanded.ptr<int16_t>(y);
                const int16_t* nextRow = expanded.ptr<int16_t>(y + 1);
                int16_t* outRow = next.ptr<int16_t>(y);
                for (int x = 1; x < rW - 1; ++x) {
                    if (curRow[x] >= 0) continue;
                    int16_t g = curRow[x - 1];
                    if (g < 0) g = curRow[x + 1];
                    if (g < 0) g = prevRow[x];
                    if (g < 0) g = nextRow[x];
                    if (g >= 0) outRow[x] = g;
                }
            }
            std::swap(expanded, next);
        }
        res.roi_group_map = expanded;
    }

    res.num_groups = static_cast<int>(groupBboxes.size());
    assignReadingOrder(groupBboxes, res.group_order);

    // Pass A: Exact silhouette + transparent-hole contours
    cv::Mat silEdgeMask(rH, rW, CV_8UC1, cv::Scalar(0));
    std::vector<std::vector<cv::Point>> rawContours;
    std::vector<cv::Vec4i> hierarchy;
    cv::findContours(fgBin.clone(), rawContours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_NONE);

    const float resScale = static_cast<float>(std::max(res.width, res.height)) / 1920.0f;
    const bool isDenseSketch = (rawContours.size() > 140);
    const double approxEps = isDenseSketch ? std::max(1.4, 1.6 * resScale) : std::max(0.8, 0.9 * resScale);
    const int chaikinPasses = isDenseSketch ? 0 : 1;

    auto findGroupForContour = [&](const std::vector<cv::Point>& pts) -> int {
        for (const auto& p : pts) {
            int x = std::clamp(p.x, 0, rW - 1);
            int y = std::clamp(p.y, 0, rH - 1);
            int16_t g = res.roi_group_map.at<int16_t>(y, x);
            if (g >= 0) return g;
        }
        return 0;
    };

    for (size_t i = 0; i < rawContours.size(); ++i) {
        double perim = cv::arcLength(rawContours[i], true);
        double area = std::abs(cv::contourArea(rawContours[i]));
        if (perim < 14.0 || area < 10.0) continue;

        if (!isDenseSketch) {
            cv::polylines(silEdgeMask, rawContours[i], true, cv::Scalar(255), 5);
        }

        TracedContour tc;
        tc.points = smoothClosedContour(rawContours[i], approxEps, chaikinPasses);
        if (tc.points.size() < 4) continue;
        finalizeContourGeometry(tc);
        if (tc.total_length < 12.0f) continue;

        cv::Rect r = cv::boundingRect(rawContours[i]);
        tc.bbox = cv::Rect(r.x + res.roi.x, r.y + res.roi.y, r.width, r.height);
        tc.sampled_color = sampleContourColor(rawContours[i], res.roi_straight_rgb, res.roi_alpha);
        tc.group_id = findGroupForContour(rawContours[i]);
        tc.sort_key = (tc.group_id >= 0 && tc.group_id < res.num_groups)
            ? res.group_order[tc.group_id] : 0.0f;
        res.contours.push_back(std::move(tc));
    }

    // Pass B: Internal multi-color region contours (e.g. YouTube white play button, PCBWay accent colors)
    if (!isDenseSketch && res.contours.size() <= 120) {
        cv::Mat innerFg;
        cv::erode(fgBin, innerFg, cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(5, 5)));

        cv::Mat smoothRgb;
        cv::GaussianBlur(res.roi_straight_rgb, smoothRgb, cv::Size(3, 3), 0.7);

        std::vector<cv::Vec3f> samples;
        const int sStride = std::max(1, static_cast<int>(std::sqrt((double)rW * rH / 6000.0)));
        for (int y = 0; y < rH; y += sStride) {
            const uint8_t* mp = innerFg.ptr<uint8_t>(y);
            const cv::Vec3f* rp = smoothRgb.ptr<cv::Vec3f>(y);
            for (int x = 0; x < rW; x += sStride) {
                if (mp[x] != 0) samples.push_back(rp[x]);
            }
        }

        if (samples.size() >= 64) {
            std::vector<cv::Vec3f> centers;
            centers.push_back(samples[0]);
            for (const auto& s : samples) {
                float minD = 1e9f;
                for (const auto& c : centers) {
                    float d = std::sqrt(
                        (s[0] - c[0]) * (s[0] - c[0]) +
                        (s[1] - c[1]) * (s[1] - c[1]) +
                        (s[2] - c[2]) * (s[2] - c[2])
                    );
                    if (d < minD) minD = d;
                }
                if (minD > 0.26f && centers.size() < 6) {
                    centers.push_back(s);
                }
            }

            if (centers.size() >= 2) {
                for (int iter = 0; iter < 5; ++iter) {
                    std::vector<cv::Vec3d> sum(centers.size(), cv::Vec3d(0, 0, 0));
                    std::vector<int> cnt(centers.size(), 0);
                    for (const auto& s : samples) {
                        int best = 0;
                        float bestD = 1e9f;
                        for (size_t k = 0; k < centers.size(); ++k) {
                            float dr = s[0] - centers[k][0];
                            float dg = s[1] - centers[k][1];
                            float db = s[2] - centers[k][2];
                            float d2 = dr * dr + dg * dg + db * db;
                            if (d2 < bestD) { bestD = d2; best = static_cast<int>(k); }
                        }
                        sum[best] += cv::Vec3d(s[0], s[1], s[2]);
                        cnt[best]++;
                    }
                    for (size_t k = 0; k < centers.size(); ++k) {
                        if (cnt[k] > 0) {
                            centers[k] = cv::Vec3f(
                                static_cast<float>(sum[k][0] / cnt[k]),
                                static_cast<float>(sum[k][1] / cnt[k]),
                                static_cast<float>(sum[k][2] / cnt[k])
                            );
                        }
                    }
                }

                std::vector<cv::Vec3f> mergedCenters;
                for (const auto& c : centers) {
                    bool dup = false;
                    for (const auto& mc : mergedCenters) {
                        float d = std::sqrt(
                            (c[0] - mc[0]) * (c[0] - mc[0]) +
                            (c[1] - mc[1]) * (c[1] - mc[1]) +
                            (c[2] - mc[2]) * (c[2] - mc[2])
                        );
                        if (d < 0.20f) { dup = true; break; }
                    }
                    if (!dup) mergedCenters.push_back(c);
                }

                if (mergedCenters.size() >= 2) {
                    cv::Mat clusterMap(rH, rW, CV_8UC1, cv::Scalar(255));
                    std::vector<int> clusterCounts(mergedCenters.size(), 0);
                    for (int y = 0; y < rH; ++y) {
                        const uint8_t* mp = innerFg.ptr<uint8_t>(y);
                        const cv::Vec3f* rp = smoothRgb.ptr<cv::Vec3f>(y);
                        uint8_t* cp = clusterMap.ptr<uint8_t>(y);
                        for (int x = 0; x < rW; ++x) {
                            if (mp[x] == 0) continue;
                            int best = 0;
                            float bestD = 1e9f;
                            for (size_t k = 0; k < mergedCenters.size(); ++k) {
                                float dr = rp[x][0] - mergedCenters[k][0];
                                float dg = rp[x][1] - mergedCenters[k][1];
                                float db = rp[x][2] - mergedCenters[k][2];
                                float d2 = dr * dr + dg * dg + db * db;
                                if (d2 < bestD) { bestD = d2; best = static_cast<int>(k); }
                            }
                            cp[x] = static_cast<uint8_t>(best);
                            clusterCounts[best]++;
                        }
                    }

                    cv::Mat openKernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(3, 3));
                    cv::Mat usedInternalMask = silEdgeMask.clone();

                    std::vector<int> clusterOrder(mergedCenters.size());
                    for (size_t k = 0; k < mergedCenters.size(); ++k) clusterOrder[k] = static_cast<int>(k);
                    std::sort(clusterOrder.begin(), clusterOrder.end(), [&](int a, int b) {
                        return clusterCounts[a] < clusterCounts[b];
                    });

                    for (int k : clusterOrder) {
                        if (clusterCounts[k] < 36) continue;
                        cv::Mat cMask = (clusterMap == static_cast<uint8_t>(k));
                        cv::morphologyEx(cMask, cMask, cv::MORPH_OPEN, openKernel);

                        std::vector<std::vector<cv::Point>> cContours;
                        cv::findContours(cMask.clone(), cContours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_NONE);

                        for (const auto& raw : cContours) {
                            double perim = cv::arcLength(raw, true);
                            double area = std::abs(cv::contourArea(raw));
                            if (perim < 24.0 || area < 36.0) continue;

                            int overlap = 0;
                            for (const auto& p : raw) {
                                if (usedInternalMask.at<uint8_t>(p.y, p.x) != 0) overlap++;
                            }
                            if (static_cast<float>(overlap) / static_cast<float>(raw.size()) > 0.55f) {
                                continue;
                            }

                            cv::polylines(usedInternalMask, raw, true, cv::Scalar(255), 5);

                            TracedContour tc;
                            tc.points = smoothClosedContour(raw, approxEps, 1);
                            if (tc.points.size() < 4) continue;
                            finalizeContourGeometry(tc);
                            if (tc.total_length < 20.0f) continue;

                            cv::Rect r = cv::boundingRect(raw);
                            tc.bbox = cv::Rect(r.x + res.roi.x, r.y + res.roi.y, r.width, r.height);
                            tc.sampled_color = mergedCenters[k];
                            tc.group_id = findGroupForContour(raw);
                            tc.sort_key = (tc.group_id >= 0 && tc.group_id < res.num_groups)
                                ? res.group_order[tc.group_id] : 0.0f;
                            res.contours.push_back(std::move(tc));
                        }
                    }
                }
            }
        }
    }

    return resPtr;
}

bool renderStrokesRGBA8(
    const CachedAnalysis& analysis,
    const OutlineParams& params,
    std::vector<float>& out_group_fill,
    cv::Mat& out_stroke_rgba8,
    cv::Rect& out_dirty_box,
    cv::Mat* out_shadow_u8,
    bool* out_has_shadow
) {
    const float p = clamp01(params.progress);
    const int rH = analysis.roi.height;
    const int rW = analysis.roi.width;
    out_group_fill.assign(std::max(1, analysis.num_groups), 0.0f);
    out_dirty_box = cv::Rect(0, 0, 0, 0);
    if (out_has_shadow) *out_has_shadow = false;

    if (rW <= 0 || rH <= 0 || p <= 0.0005f) {
        return false;
    }
    if (p >= 0.9995f) {
        std::fill(out_group_fill.begin(), out_group_fill.end(), 1.0f);
        if (params.drop_shadow && out_shadow_u8 && !analysis.roi_full_shadow.empty()) {
            analysis.roi_full_shadow.copyTo(*out_shadow_u8);
            if (out_has_shadow) *out_has_shadow = true;
        }
        return false;
    }

    const bool isAllTogether = (params.draw_order == DrawOrder::AllTogether) || (analysis.num_groups <= 1);
    const bool reverseOrder = (params.draw_order == DrawOrder::RightToLeft);

    if (isAllTogether) {
        float fillP = easeInOutCubic((p - 0.60f) / 0.40f);
        std::fill(out_group_fill.begin(), out_group_fill.end(), fillP);
    } else {
        constexpr float kStaggerSpan = 0.42f;
        constexpr float kFillStartOffset = 0.34f;
        constexpr float kFillDur = 0.24f;
        for (int g = 0; g < analysis.num_groups; ++g) {
            float ord = reverseOrder ? (1.0f - analysis.group_order[g]) : analysis.group_order[g];
            float gStart = ord * kStaggerSpan;
            out_group_fill[g] = easeInOutCubic((p - (gStart + kFillStartOffset)) / kFillDur);
        }
    }

    const float resScale = static_cast<float>(std::max(analysis.width, analysis.height)) / 1920.0f;
    const float strokePx = std::max(1.0f, params.outline_width * std::max(0.5f, resScale));
    // Draw at 2x width and clip strictly inside analysis.roi_alpha so strokes align INSIDE the text/logo edge!
    // That way any Outline Width (1..15) stays flush with the final silhouette with zero morphing on fill.
    const int thickness = std::max(2, static_cast<int>(std::lround(strokePx * 2.0f)));
    const int pad = thickness + 3;

    struct StrokeBucket {
        cv::Vec3f color;
        float opacity = 1.0f;
        cv::Rect box;
        bool hasBox = false;
        std::vector<std::vector<cv::Point>> polys;
    };

    std::unordered_map<uint32_t, size_t> bucketIndex;
    std::vector<StrokeBucket> buckets;
    buckets.reserve(12);

    std::vector<cv::Point> tmpPoly;
    for (const auto& tc : analysis.contours) {
        float drawFrac = 0.0f;
        float fillAmt = 0.0f;

        if (isAllTogether) {
            drawFrac = easeInOutCubic(p / 0.60f);
            fillAmt = out_group_fill[0];
        } else {
            constexpr float kStaggerSpan = 0.42f;
            constexpr float kDrawDur = 0.34f;
            float ord = reverseOrder ? (1.0f - tc.sort_key) : tc.sort_key;
            float cStart = ord * kStaggerSpan;
            drawFrac = easeInOutCubic((p - cStart) / kDrawDur);
            fillAmt = (tc.group_id >= 0 && tc.group_id < static_cast<int>(out_group_fill.size()))
                ? out_group_fill[tc.group_id] : 0.0f;
        }

        float strokeOpacity = 1.0f - smoothstep(0.15f, 0.95f, fillAmt);
        if (drawFrac <= 0.001f || strokeOpacity <= 0.001f) continue;

        cv::Rect pBox;
        if (!buildPartialPolylineShift4(tc, drawFrac, tmpPoly, pBox)) continue;

        cv::Vec3f strokeCol = (params.color_mode == OutlineColorMode::CustomColor)
            ? params.custom_color
            : tc.sampled_color;

        uint32_t r5 = static_cast<uint32_t>(std::clamp<int>(static_cast<int>(std::lround(strokeCol[0] * 31.0f)), 0, 31));
        uint32_t g5 = static_cast<uint32_t>(std::clamp<int>(static_cast<int>(std::lround(strokeCol[1] * 31.0f)), 0, 31));
        uint32_t b5 = static_cast<uint32_t>(std::clamp<int>(static_cast<int>(std::lround(strokeCol[2] * 31.0f)), 0, 31));
        uint32_t a4 = static_cast<uint32_t>(std::clamp<int>(static_cast<int>(std::lround(strokeOpacity * 8.0f)), 1, 8));
        uint32_t key = (r5 << 14) | (g5 << 9) | (b5 << 4) | a4;

        auto it = bucketIndex.find(key);
        size_t idx = 0;
        if (it == bucketIndex.end()) {
            idx = buckets.size();
            bucketIndex[key] = idx;
            StrokeBucket b;
            b.color = strokeCol;
            b.opacity = static_cast<float>(a4) / 8.0f;
            buckets.push_back(std::move(b));
        } else {
            idx = it->second;
        }

        StrokeBucket& bucket = buckets[idx];
        bucket.polys.push_back(tmpPoly);
        if (!bucket.hasBox) {
            bucket.box = pBox;
            bucket.hasBox = true;
        } else {
            bucket.box |= pBox;
        }
    }

    bool hasDirty = false;
    if (!buckets.empty()) {
        std::memset(out_stroke_rgba8.data, 0, static_cast<size_t>(rH) * out_stroke_rgba8.step);

        thread_local cv::Mat tlMaskBuf;
        tlMaskBuf.create(rH, rW, CV_8UC1);
        cv::Mat& maskBuf = tlMaskBuf;

        for (auto& bucket : buckets) {
            if (!bucket.hasBox || bucket.polys.empty()) continue;
            int x1 = std::max(0, bucket.box.x - pad);
            int y1 = std::max(0, bucket.box.y - pad);
            int x2 = std::min(rW, bucket.box.x + bucket.box.width + pad);
            int y2 = std::min(rH, bucket.box.y + bucket.box.height + pad);
            if (x2 <= x1 || y2 <= y1) continue;

            cv::Rect region(x1, y1, x2 - x1, y2 - y1);
            if (!hasDirty) {
                out_dirty_box = region;
                hasDirty = true;
            } else {
                out_dirty_box |= region;
            }

            cv::Mat maskRoi = maskBuf(region);
            maskRoi.setTo(0);

            const int offX = x1 << 4;
            const int offY = y1 << 4;
            for (auto& poly : bucket.polys) {
                for (auto& pt : poly) {
                    pt.x -= offX;
                    pt.y -= offY;
                }
            }

            cv::polylines(maskRoi, bucket.polys, false, cv::Scalar(255), thickness, cv::LINE_AA, 4);

            // Round both start and end tips of every traced stroke smoothly
            const int capRadShift4 = std::max(8, (thickness << 3));
            for (const auto& poly : bucket.polys) {
                if (poly.empty()) continue;
                cv::circle(maskRoi, poly.front(), capRadShift4, cv::Scalar(255), cv::FILLED, cv::LINE_AA, 4);
                if (poly.size() > 1) {
                    cv::circle(maskRoi, poly.back(), capRadShift4, cv::Scalar(255), cv::FILLED, cv::LINE_AA, 4);
                }
            }

            const float cr = bucket.color[0];
            const float cg = bucket.color[1];
            const float cb = bucket.color[2];
            const float op = bucket.opacity;
            constexpr float inv255 = 1.0f / 255.0f;

            cv::parallel_for_(cv::Range(y1, y2), [&](const cv::Range& range) {
                for (int y = range.start; y < range.end; ++y) {
                    const uint8_t* mp = maskBuf.ptr<uint8_t>(y) + x1;
                    const float* fgA = analysis.roi_alpha.ptr<float>(y) + x1;
                    cv::Vec4b* dst = out_stroke_rgba8.ptr<cv::Vec4b>(y) + x1;
                    const int len = x2 - x1;
                    for (int i = 0; i < len; ++i) {
                        uint8_t m = mp[i];
                        if (m == 0) continue;
                        float clipA = fgA[i];
                        if (clipA <= 0.002f) continue;
                        float sa = (m * inv255) * op * clipA;
                        float invSa = 1.0f - sa;
                        cv::Vec4b d = dst[i];
                        float dr = (d[0] * inv255) * invSa + cr * sa;
                        float dg = (d[1] * inv255) * invSa + cg * sa;
                        float db = (d[2] * inv255) * invSa + cb * sa;
                        float da = (d[3] * inv255) * invSa + sa;
                        dst[i] = cv::Vec4b(
                            static_cast<uint8_t>(clamp01(dr) * 255.0f + 0.5f),
                            static_cast<uint8_t>(clamp01(dg) * 255.0f + 0.5f),
                            static_cast<uint8_t>(clamp01(db) * 255.0f + 0.5f),
                            static_cast<uint8_t>(clamp01(da) * 255.0f + 0.5f)
                        );
                    }
                }
            });
        }
    }

    // Unified soft drop shadow computed from combined (stroke + fill) alpha, strictly behind both layers
    if (params.drop_shadow && out_shadow_u8) {
        thread_local cv::Mat tlCombAlpha;
        thread_local cv::Mat tlCombBlur;
        tlCombAlpha.create(rH, rW, CV_8UC1);
        cv::Mat& combAlpha = tlCombAlpha;

        const bool hasAnyFill = std::any_of(out_group_fill.begin(), out_group_fill.end(), [](float v) { return v > 0.001f; });
        const float globalF = isAllTogether ? out_group_fill[0] : -1.0f;

        if (hasDirty || hasAnyFill) {
            cv::parallel_for_(cv::Range(0, rH), [&](const cv::Range& range) {
                for (int y = range.start; y < range.end; ++y) {
                    const float* faRow = hasAnyFill ? analysis.roi_alpha.ptr<float>(y) : nullptr;
                    const int16_t* gmRow = (hasAnyFill && globalF < 0.0f) ? analysis.roi_group_map.ptr<int16_t>(y) : nullptr;
                    const cv::Vec4b* stRow = hasDirty ? out_stroke_rgba8.ptr<cv::Vec4b>(y) : nullptr;
                    uint8_t* dstA = combAlpha.ptr<uint8_t>(y);
                    for (int x = 0; x < rW; ++x) {
                        uint8_t a = stRow ? stRow[x][3] : 0;
                        if (faRow) {
                            float f = globalF;
                            if (f < 0.0f) {
                                int g = gmRow[x];
                                f = (g >= 0 && g < static_cast<int>(out_group_fill.size())) ? out_group_fill[g] : 0.0f;
                            }
                            if (f > 0.001f) {
                                uint8_t fa8 = static_cast<uint8_t>(clamp01(faRow[x] * f) * 255.0f + 0.5f);
                                if (fa8 > a) a = fa8;
                            }
                        }
                        dstA[x] = a;
                    }
                }
            });

            if (hasDirty && strokePx <= 2.0f) {
                // Slightly thicken thin 1px-2px outline strokes in the shadow source so outline & filled shadow density match
                cv::Mat dilKernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(3, 3));
                cv::dilate(combAlpha, combAlpha, dilKernel);
            }

            const float shScale = std::max(0.5f, resScale);
            const int shOffX = std::max(1, static_cast<int>(std::lround(3.0f * shScale)));
            const int shOffY = std::max(2, static_cast<int>(std::lround(6.0f * shScale)));
            const float shSigma = std::max(2.5f, 5.5f * shScale);
            const int shRad = std::max(6, static_cast<int>(std::ceil(shSigma * 3.0f)));
            const int kSize = (shRad * 2) | 1;

            cv::GaussianBlur(combAlpha, tlCombBlur, cv::Size(kSize, kSize), shSigma, shSigma, cv::BORDER_CONSTANT);
            const cv::Mat& blurRef = tlCombBlur;
            cv::Mat& shOut = *out_shadow_u8;
            constexpr float kShadowOpacity = 0.50f;

            cv::parallel_for_(cv::Range(0, rH), [&](const cv::Range& range) {
                for (int y = range.start; y < range.end; ++y) {
                    uint8_t* dstRow = shOut.ptr<uint8_t>(y);
                    if (y < shOffY) {
                        std::memset(dstRow, 0, static_cast<size_t>(rW));
                        continue;
                    }
                    const uint8_t* bRow = blurRef.ptr<uint8_t>(y - shOffY);
                    for (int x = 0; x < shOffX && x < rW; ++x) dstRow[x] = 0;
                    for (int x = shOffX; x < rW; ++x) {
                        dstRow[x] = static_cast<uint8_t>(bRow[x - shOffX] * kShadowOpacity + 0.5f);
                    }
                }
            });

            if (out_has_shadow) *out_has_shadow = true;
        }
    }

    return hasDirty;
}

cv::Mat renderOutlineAndFill(
    const cv::Mat& src_rgba32f,
    const OutlineParams& params,
    OutlineCache* cache
) {
    const int H = src_rgba32f.rows;
    const int W = src_rgba32f.cols;
    cv::Mat out(H, W, CV_32FC4, cv::Scalar(0.0f, 0.0f, 0.0f, 0.0f));

    const float p = clamp01(params.progress);
    if (p <= 0.0005f) {
        return out;
    }

    const uint64_t h = hashFrameRGBA32F(src_rgba32f);
    std::shared_ptr<const CachedAnalysis> analysisPtr = cache ? cache->tryGet(h, W, H, params.remove_bg) : nullptr;
    if (!analysisPtr) {
        analysisPtr = analyzeFrameToCache(src_rgba32f, h, params.remove_bg);
        if (cache) cache->store(analysisPtr);
    }

    const CachedAnalysis& analysis = *analysisPtr;
    if (analysis.roi.width <= 0 || analysis.roi.height <= 0) {
        return out;
    }

    const cv::Rect& roi = analysis.roi;
    const int rH = roi.height;
    const int rW = roi.width;

    if (p >= 0.9995f) {
        const bool useSh = params.drop_shadow && !analysis.roi_full_shadow.empty();
        constexpr float inv255 = 1.0f / 255.0f;
        cv::parallel_for_(cv::Range(0, rH), [&](const cv::Range& range) {
            for (int y = range.start; y < range.end; ++y) {
                const cv::Vec3f* rgbRow = analysis.roi_straight_rgb.ptr<cv::Vec3f>(y);
                const float* aRow = analysis.roi_alpha.ptr<float>(y);
                const uint8_t* shRow = useSh ? analysis.roi_full_shadow.ptr<uint8_t>(y) : nullptr;
                cv::Vec4f* outRow = out.ptr<cv::Vec4f>(roi.y + y) + roi.x;
                for (int x = 0; x < rW; ++x) {
                    float a = aRow[x];
                    float outA = shRow ? clamp01(a + (shRow[x] * inv255) * (1.0f - a)) : a;
                    outRow[x] = cv::Vec4f(rgbRow[x][0] * a, rgbRow[x][1] * a, rgbRow[x][2] * a, outA);
                }
            }
        });
        return out;
    }

    thread_local cv::Mat tlStrokeRgba8;
    thread_local cv::Mat tlShadowU8;
    tlStrokeRgba8.create(rH, rW, CV_8UC4);
    if (params.drop_shadow) tlShadowU8.create(rH, rW, CV_8UC1);
    cv::Mat& strokeRgba8 = tlStrokeRgba8;
    cv::Mat& shadowU8 = tlShadowU8;

    std::vector<float> groupFill;
    cv::Rect dirtyBox;
    bool hasShadow = false;
    bool hasStrokes = renderStrokesRGBA8(
        analysis, params, groupFill, strokeRgba8, dirtyBox,
        params.drop_shadow ? &shadowU8 : nullptr, &hasShadow
    );

    constexpr float inv255 = 1.0f / 255.0f;
    cv::parallel_for_(cv::Range(0, rH), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const cv::Vec3f* fgRgb = analysis.roi_straight_rgb.ptr<cv::Vec3f>(y);
            const float* fgA = analysis.roi_alpha.ptr<float>(y);
            const int16_t* gMap = analysis.roi_group_map.ptr<int16_t>(y);
            const cv::Vec4b* sRow = hasStrokes ? strokeRgba8.ptr<cv::Vec4b>(y) : nullptr;
            const uint8_t* shRow = hasShadow ? shadowU8.ptr<uint8_t>(y) : nullptr;
            cv::Vec4f* dst = out.ptr<cv::Vec4f>(roi.y + y) + roi.x;

            for (int x = 0; x < rW; ++x) {
                int g = gMap[x];
                float fillFactor = (g >= 0 && g < static_cast<int>(groupFill.size())) ? groupFill[g] : 0.0f;
                float fa = fgA[x] * fillFactor;
                float shA = shRow ? (shRow[x] * inv255) : 0.0f;
                float fr = fgRgb[x][0] * fa;
                float fg = fgRgb[x][1] * fa;
                float fb = fgRgb[x][2] * fa;
                float baseA = clamp01(fa + shA * (1.0f - fa));

                if (sRow && sRow[x][3] > 0) {
                    float sr = sRow[x][0] * inv255;
                    float sg = sRow[x][1] * inv255;
                    float sb = sRow[x][2] * inv255;
                    float sa = sRow[x][3] * inv255;
                    float invSa = 1.0f - sa;
                    dst[x] = cv::Vec4f(
                        sr + fr * invSa,
                        sg + fg * invSa,
                        sb + fb * invSa,
                        clamp01(sa + baseA * invSa)
                    );
                } else {
                    dst[x] = cv::Vec4f(fr, fg, fb, baseA);
                }
            }
        }
    });

    return out;
}

} // namespace simple_outline
