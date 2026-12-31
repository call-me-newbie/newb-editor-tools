#include "deflicker_core.hpp"

#include <opencv2/imgproc.hpp>
#include <opencv2/video/tracking.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace hybrid_deflicker {

bool DeflickerCache::getGray(uint64_t key, FlowGrays& out) {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = gray_map_.find(key);
    if (it == gray_map_.end()) return false;
    gray_list_.splice(gray_list_.begin(), gray_list_, it->second);
    out = it->second->second;
    return true;
}

void DeflickerCache::putGray(uint64_t key, const FlowGrays& val) {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = gray_map_.find(key);
    if (it != gray_map_.end()) {
        it->second->second = val;
        gray_list_.splice(gray_list_.begin(), gray_list_, it->second);
        return;
    }
    gray_list_.emplace_front(key, val);
    gray_map_[key] = gray_list_.begin();
    while (gray_list_.size() > kMaxGrays) {
        gray_map_.erase(gray_list_.back().first);
        gray_list_.pop_back();
    }
}

bool DeflickerCache::getFlowPair(uint64_t key, FlowPairData& out) {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = flow_map_.find(key);
    if (it == flow_map_.end()) return false;
    flow_list_.splice(flow_list_.begin(), flow_list_, it->second);
    out = it->second->second;
    return true;
}

void DeflickerCache::putFlowPair(uint64_t key, const FlowPairData& val) {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = flow_map_.find(key);
    if (it != flow_map_.end()) {
        it->second->second = val;
        flow_list_.splice(flow_list_.begin(), flow_list_, it->second);
        return;
    }
    flow_list_.emplace_front(key, val);
    flow_map_[key] = flow_list_.begin();
    while (flow_list_.size() > kMaxFlows) {
        flow_map_.erase(flow_list_.back().first);
        flow_list_.pop_back();
    }
}

bool DeflickerCache::getHybrid(uint64_t key, HybridFlowResult& out) {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = hybrid_map_.find(key);
    if (it == hybrid_map_.end()) return false;
    hybrid_list_.splice(hybrid_list_.begin(), hybrid_list_, it->second);
    out = it->second->second;
    return true;
}

void DeflickerCache::putHybrid(uint64_t key, const HybridFlowResult& val) {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = hybrid_map_.find(key);
    if (it != hybrid_map_.end()) {
        it->second->second = val;
        hybrid_list_.splice(hybrid_list_.begin(), hybrid_list_, it->second);
        return;
    }
    hybrid_list_.emplace_front(key, val);
    hybrid_map_[key] = hybrid_list_.begin();
    while (hybrid_list_.size() > kMaxHybrids) {
        hybrid_map_.erase(hybrid_list_.back().first);
        hybrid_list_.pop_back();
    }
}

void computeFlowDims(int w, int h, int requested_flow_w, int& flow_w, int& flow_h) {
    flow_w = std::min(requested_flow_w, w);
    flow_h = static_cast<int>(std::lround(static_cast<double>(h) * flow_w / std::max(w, 1)));
    // Multiples of 4 so half-res coarse (flow_w/2, flow_h/2) is always even
    flow_w = std::max(64, (flow_w / 4) * 4);
    flow_h = std::max(64, (flow_h / 4) * 4);
}

void computeLowFreqDims(int w, int h, int& low_w, int& low_h) {
    // Resolution-adaptive illumination scale:
    //   <= 2560px (720p/1080p/Half-4K): half-res (sigma ~ 2-3 full-res px)
    //   >  2560px (4K+):                quarter-res (sigma ~ 4-5 full-res px, <12 MB VRAM)
    const int div = (w > 2560) ? 4 : 2;
    low_w = std::max(16, (w + div - 1) / div);
    low_h = std::max(16, (h + div - 1) / div);
}

namespace {

inline float smoothstepF(float edge0, float edge1, float x) {
    const float denom = edge1 - edge0;
    if (std::fabs(denom) < 1e-8f) return (x >= edge1) ? 1.0f : 0.0f;
    const float t = std::clamp((x - edge0) / denom, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline uint64_t fnvMix(uint64_t h, uint64_t v) {
    h ^= v;
    h *= 1099511628211ULL;
    return h;
}

uint64_t hashLuma32F(const cv::Mat& luma32f) {
    uint64_t h = 14695981039346656037ULL;
    const int rows = luma32f.rows;
    const int cols = luma32f.cols;
    h = fnvMix(h, static_cast<uint64_t>(rows));
    h = fnvMix(h, static_cast<uint64_t>(cols));
    if (rows <= 0 || cols <= 0) return h;

    constexpr int kGrid = 16;
    for (int gy = 0; gy < kGrid; ++gy) {
        const int y = (gy * (rows - 1)) / (kGrid - 1);
        const float* row = luma32f.ptr<float>(y);
        for (int gx = 0; gx < kGrid; ++gx) {
            const int x = (gx * (cols - 1)) / (kGrid - 1);
            // Quantize to 0.25 luma step so identical frames hash deterministically
            const int q = static_cast<int>(std::lround(row[x] * 4.0f));
            h = fnvMix(h, static_cast<uint64_t>(static_cast<uint32_t>(q)));
        }
    }
    return h;
}

uint64_t hashRGBA32F(const cv::Mat& rgba32f) {
    uint64_t h = 14695981039346656037ULL;
    const int rows = rgba32f.rows;
    const int cols = rgba32f.cols;
    h = fnvMix(h, static_cast<uint64_t>(rows));
    h = fnvMix(h, static_cast<uint64_t>(cols));
    if (rows <= 0 || cols <= 0) return h;

    constexpr int kGrid = 16;
    for (int gy = 0; gy < kGrid; ++gy) {
        const int y = (gy * (rows - 1)) / (kGrid - 1);
        const cv::Vec4f* row = rgba32f.ptr<cv::Vec4f>(y);
        for (int gx = 0; gx < kGrid; ++gx) {
            const int x = (gx * (cols - 1)) / (kGrid - 1);
            const cv::Vec4f& p = row[x];
            uint32_t rBits = 0, gBits = 0, bBits = 0;
            std::memcpy(&rBits, &p[0], sizeof(uint32_t));
            std::memcpy(&gBits, &p[1], sizeof(uint32_t));
            std::memcpy(&bBits, &p[2], sizeof(uint32_t));
            h = fnvMix(h, rBits);
            h = fnvMix(h, gBits);
            h = fnvMix(h, bBits);
        }
    }
    return h;
}

cv::Mat downsampleRGBAToLuma32F(const cv::Mat& rgba32f, int flow_w, int flow_h) {
    const int src_h = rgba32f.rows;
    const int src_w = rgba32f.cols;
    cv::Mat gray(flow_h, flow_w, CV_32FC1);
    const double scale_x = static_cast<double>(src_w) / static_cast<double>(flow_w);
    const double scale_y = static_cast<double>(src_h) / static_cast<double>(flow_h);

    cv::parallel_for_(cv::Range(0, flow_h), [&](const cv::Range& range) {
        for (int dy = range.start; dy < range.end; ++dy) {
            const int sy0 = std::clamp(static_cast<int>(std::floor(dy * scale_y)), 0, src_h - 1);
            const int sy1 = std::clamp(static_cast<int>(std::ceil((dy + 1) * scale_y)), sy0 + 1, src_h);
            float* dst = gray.ptr<float>(dy);

            for (int dx = 0; dx < flow_w; ++dx) {
                const int sx0 = std::clamp(static_cast<int>(std::floor(dx * scale_x)), 0, src_w - 1);
                const int sx1 = std::clamp(static_cast<int>(std::ceil((dx + 1) * scale_x)), sx0 + 1, src_w);

                float sum = 0.0f;
                int count = 0;
                for (int sy = sy0; sy < sy1; ++sy) {
                    const cv::Vec4f* srow = rgba32f.ptr<cv::Vec4f>(sy);
                    for (int sx = sx0; sx < sx1; ++sx) {
                        const cv::Vec4f& px = srow[sx];
                        const float r = std::clamp(px[0], 0.0f, 1.0f);
                        const float g = std::clamp(px[1], 0.0f, 1.0f);
                        const float b = std::clamp(px[2], 0.0f, 1.0f);
                        sum += 0.2126f * r + 0.7152f * g + 0.0722f * b;
                        ++count;
                    }
                }
                dst[dx] = (sum / static_cast<float>(count)) * 255.0f;
            }
        }
    });
    return gray;
}

/**
 * Flicker-invariant local zero-mean, unit-variance normalization.
 * Uses OpenCV SIMD GaussianBlur on tiny 640x480 & 320x240 mats (~2 ms/frame,
 * cached across consecutive playback frames so only 1 new frame runs per step).
 */
FlowGrays computeFlowGrays(const cv::Mat& gray) {
    const double s_ratio = std::clamp(static_cast<double>(gray.cols) / 960.0, 0.5, 1.5);

    auto normalizeGray = [&](const cv::Mat& src, double pre_sigma, double local_sigma, float std_floor) -> cv::Mat {
        cv::Mat smooth, local_mean, diff, diff_sq, local_var, local_std, norm, out_u8;
        cv::GaussianBlur(src, smooth, cv::Size(0, 0), pre_sigma);
        cv::GaussianBlur(smooth, local_mean, cv::Size(0, 0), local_sigma);
        cv::subtract(smooth, local_mean, diff);
        cv::multiply(diff, diff, diff_sq);
        cv::GaussianBlur(diff_sq, local_var, cv::Size(0, 0), local_sigma);
        cv::max(local_var, 0.0, local_var);
        cv::sqrt(local_var, local_std);
        local_std += std_floor;

        cv::divide(diff, local_std, norm);
        cv::min(norm, 3.0, norm);
        cv::max(norm, -3.0, norm);
        // Map norm=0.0 to exact integer 128.0 (avoids 127.5 rounding flip on flat surfaces!)
        norm = norm * (254.0f / 6.0f) + 128.0f;
        norm.convertTo(out_u8, CV_8UC1);
        return out_u8;
    };

    cv::Mat gray_half;
    cv::resize(gray, gray_half, cv::Size(gray.cols / 2, gray.rows / 2), 0, 0, cv::INTER_AREA);

    FlowGrays out;
    cv::parallel_for_(cv::Range(0, 2), [&](const cv::Range& r) {
        for (int i = r.start; i < r.end; ++i) {
            if (i == 0) out.fine = normalizeGray(gray, 0.8, 12.0 * s_ratio, 10.0f);
            else        out.coarse_half = normalizeGray(gray_half, 1.0, 7.0 * s_ratio, 18.0f);
        }
    });
    return out;
}

// Fine DIS at 640px: tracks walking people/dogs cleanly without trails or blur
cv::Ptr<cv::DISOpticalFlow> createBestFineDIS() {
    auto dis = cv::DISOpticalFlow::create(cv::DISOpticalFlow::PRESET_MEDIUM);
    dis->setFinestScale(1);
    dis->setPatchSize(8);
    dis->setPatchStride(4);
    dis->setGradientDescentIterations(16);
    dis->setVariationalRefinementIterations(4);
    dis->setVariationalRefinementAlpha(13.0f);
    return dis;
}

// Half-res coarse DIS at 320px: matches finestScale=2 at 640px for flat night
// pavement stability while running ~4x faster
cv::Ptr<cv::DISOpticalFlow> createHalfCoarseDIS() {
    auto dis = cv::DISOpticalFlow::create(cv::DISOpticalFlow::PRESET_MEDIUM);
    dis->setFinestScale(1);
    dis->setPatchSize(12);
    dis->setPatchStride(4);
    dis->setGradientDescentIterations(16);
    dis->setVariationalRefinementIterations(6);
    dis->setVariationalRefinementAlpha(38.0f);
    return dis;
}

void buildMeshgrid(int w, int h, cv::Mat& gx, cv::Mat& gy) {
    gx.create(h, w, CV_32FC1);
    gy.create(h, w, CV_32FC1);
    cv::parallel_for_(cv::Range(0, h), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            float* px = gx.ptr<float>(y);
            float* py = gy.ptr<float>(y);
            const float fy = static_cast<float>(y);
            for (int x = 0; x < w; ++x) {
                px[x] = static_cast<float>(x);
                py[x] = fy;
            }
        }
    });
}

cv::Mat computeFbError(
    const cv::Mat& f01,
    const cv::Mat& f10,
    const cv::Mat& gx,
    const cv::Mat& gy
) {
    std::vector<cv::Mat> ch01(2), ch10(2);
    cv::split(f01, ch01);
    cv::split(f10, ch10);

    cv::Mat mx = gx + ch01[0];
    cv::Mat my = gy + ch01[1];

    cv::Mat rx, ry;
    cv::remap(ch10[0], rx, mx, my, cv::INTER_LINEAR, cv::BORDER_CONSTANT, cv::Scalar(0));
    cv::remap(ch10[1], ry, mx, my, cv::INTER_LINEAR, cv::BORDER_CONSTANT, cv::Scalar(0));

    cv::Mat dx = ch01[0] + rx;
    cv::Mat dy = ch01[1] + ry;
    cv::Mat err;
    cv::magnitude(dx, dy, err);
    return err;
}

FlowPairData getOrComputeFlowPair(
    const FlowGrays& curr_g,
    uint64_t curr_hash,
    const FlowGrays& nbr_g,
    uint64_t nbr_hash,
    DeflickerCache* cache
) {
    const bool swapped = (nbr_hash < curr_hash);
    const uint64_t ha = swapped ? nbr_hash : curr_hash;
    const uint64_t hb = swapped ? curr_hash : nbr_hash;
    uint64_t key = fnvMix(fnvMix(ha, hb), static_cast<uint64_t>(curr_g.fine.cols));

    FlowPairData cached;
    if (cache && cache->getFlowPair(key, cached)) {
        if (!swapped) return cached;
        return {cached.ff_ba, cached.ff_ab, cached.fc_ba, cached.fc_ab};
    }

    const FlowGrays& ga = swapped ? nbr_g : curr_g;
    const FlowGrays& gb = swapped ? curr_g : nbr_g;
    const cv::Size fullSize = ga.fine.size();

    FlowPairData computed;
    cv::Mat fc_ab_half, fc_ba_half;

    // Run all 4 independent DIS passes concurrently across cores
    cv::parallel_for_(cv::Range(0, 4), [&](const cv::Range& range) {
        for (int task = range.start; task < range.end; ++task) {
            if (task == 0) {
                auto dis = createBestFineDIS();
                dis->calc(ga.fine, gb.fine, computed.ff_ab);
            } else if (task == 1) {
                auto dis = createBestFineDIS();
                dis->calc(gb.fine, ga.fine, computed.ff_ba);
            } else if (task == 2) {
                auto dis = createHalfCoarseDIS();
                dis->calc(ga.coarse_half, gb.coarse_half, fc_ab_half);
                cv::GaussianBlur(fc_ab_half, fc_ab_half, cv::Size(0, 0), 1.0);
                cv::resize(fc_ab_half, computed.fc_ab, fullSize, 0, 0, cv::INTER_LINEAR);
                computed.fc_ab *= 2.0f;
            } else {
                auto dis = createHalfCoarseDIS();
                dis->calc(gb.coarse_half, ga.coarse_half, fc_ba_half);
                cv::GaussianBlur(fc_ba_half, fc_ba_half, cv::Size(0, 0), 1.0);
                cv::resize(fc_ba_half, computed.fc_ba, fullSize, 0, 0, cv::INTER_LINEAR);
                computed.fc_ba *= 2.0f;
            }
        }
    });

    if (cache) {
        cache->putFlowPair(key, computed);
    }
    if (!swapped) return computed;
    return {computed.ff_ba, computed.ff_ab, computed.fc_ba, computed.fc_ab};
}

HybridFlowResult computeHybridFlowAndWeight(
    const FlowGrays& curr_g,
    uint64_t curr_hash,
    const FlowGrays& nbr_g,
    uint64_t nbr_hash,
    DeflickerCache* cache,
    const cv::Mat& gx,
    const cv::Mat& gy,
    float fb_thresh,
    float fb_sigma,
    float struct_thresh,
    float struct_sigma
) {
    const int fh = curr_g.fine.rows;
    const int fw = curr_g.fine.cols;

    const uint64_t hyb_key = fnvMix(fnvMix(curr_hash, nbr_hash), static_cast<uint64_t>(fw));
    HybridFlowResult cached_hyb;
    if (cache && cache->getHybrid(hyb_key, cached_hyb)) {
        return cached_hyb;
    }

    FlowPairData fp = getOrComputeFlowPair(curr_g, curr_hash, nbr_g, nbr_hash, cache);
    const cv::Mat& ff_cn = fp.ff_ab;
    const cv::Mat& ff_nc = fp.ff_ba;
    const cv::Mat& fc_cn = fp.fc_ab;
    const cv::Mat& fc_nc = fp.fc_ba;

    cv::Mat fb_f, fb_c;
    cv::parallel_for_(cv::Range(0, 2), [&](const cv::Range& r) {
        for (int i = r.start; i < r.end; ++i) {
            if (i == 0) fb_f = computeFbError(ff_cn, ff_nc, gx, gy);
            else        fb_c = computeFbError(fc_cn, fc_nc, gx, gy);
        }
    });

    std::vector<cv::Mat> ch_f(2), ch_c(2);
    cv::split(ff_cn, ch_f);
    cv::split(fc_cn, ch_c);

    cv::Mat wf_u8, wc_u8;
    cv::remap(nbr_g.fine, wf_u8, gx + ch_f[0], gy + ch_f[1], cv::INTER_LINEAR, cv::BORDER_REPLICATE);
    cv::remap(nbr_g.fine, wc_u8, gx + ch_c[0], gy + ch_c[1], cv::INTER_LINEAR, cv::BORDER_REPLICATE);

    cv::Mat curr_f32, wf_f32, wc_f32, err_f, err_c;
    curr_g.fine.convertTo(curr_f32, CV_32FC1);
    wf_u8.convertTo(wf_f32, CV_32FC1);
    wc_u8.convertTo(wc_f32, CV_32FC1);

    cv::GaussianBlur(cv::abs(curr_f32 - wf_f32), err_f, cv::Size(5, 5), 1.0);
    cv::GaussianBlur(cv::abs(curr_f32 - wc_f32), err_c, cv::Size(5, 5), 1.0);

    const float fb_scale = std::clamp(static_cast<float>(fw) / 960.0f, 0.5f, 1.5f);
    const float eff_fb_thresh = fb_thresh * fb_scale;
    const float eff_fb_sigma = fb_sigma * fb_scale;
    const float coarse_trigger = 0.55f * fb_scale;

    // Switch fine -> coarse across isolated flat-surface glitch pockets
    cv::Mat raw_coarse(fh, fw, CV_32FC1);
    cv::parallel_for_(cv::Range(0, fh), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const float* p_fbf = fb_f.ptr<float>(y);
            const float* p_fbc = fb_c.ptr<float>(y);
            const float* p_ef = err_f.ptr<float>(y);
            const float* p_ec = err_c.ptr<float>(y);
            float* dst = raw_coarse.ptr<float>(y);
            for (int x = 0; x < fw; ++x) {
                const bool use_c = (p_fbf[x] > coarse_trigger) &&
                                   (p_fbc[x] < p_fbf[x] * 0.85f) &&
                                   (p_ec[x] <= p_ef[x] + 10.0f);
                dst[x] = use_c ? 1.0f : 0.0f;
            }
        }
    });

    cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(7, 7));
    cv::dilate(raw_coarse, raw_coarse, kernel);
    cv::Mat alpha_c;
    cv::GaussianBlur(raw_coarse, alpha_c, cv::Size(0, 0), 2.0);

    HybridFlowResult res;
    res.flow.create(fh, fw, CV_32FC2);
    res.warped_f32.create(fh, fw, CV_32FC1);
    res.fb_eff.create(fh, fw, CV_32FC1);
    res.err_eff.create(fh, fw, CV_32FC1);
    cv::Mat w_raw(fh, fw, CV_32FC1);

    const float inv_fb_sig2 = 1.0f / std::max(eff_fb_sigma * eff_fb_sigma, 1e-6f);
    const float inv_st_sig2 = 1.0f / std::max(struct_sigma * struct_sigma, 1e-6f);
    const float max_x = static_cast<float>(fw - 1);
    const float max_y = static_cast<float>(fh - 1);

    cv::parallel_for_(cv::Range(0, fh), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const cv::Vec2f* p_ff = ff_cn.ptr<cv::Vec2f>(y);
            const cv::Vec2f* p_fc = fc_cn.ptr<cv::Vec2f>(y);
            const float* p_ac = alpha_c.ptr<float>(y);
            const float* p_fbf = fb_f.ptr<float>(y);
            const float* p_fbc = fb_c.ptr<float>(y);
            const float* p_ef = err_f.ptr<float>(y);
            const float* p_ec = err_c.ptr<float>(y);
            const float* p_wf = wf_f32.ptr<float>(y);
            const float* p_wc = wc_f32.ptr<float>(y);
            cv::Vec2f* dst_f = res.flow.ptr<cv::Vec2f>(y);
            float* dst_w = w_raw.ptr<float>(y);
            float* dst_wg = res.warped_f32.ptr<float>(y);
            float* dst_fb = res.fb_eff.ptr<float>(y);
            float* dst_er = res.err_eff.ptr<float>(y);
            const float fy = static_cast<float>(y);

            for (int x = 0; x < fw; ++x) {
                const float a = std::clamp(p_ac[x], 0.0f, 1.0f);
                const float oma = 1.0f - a;

                const float fx_v = oma * p_ff[x][0] + a * p_fc[x][0];
                const float fy_v = oma * p_ff[x][1] + a * p_fc[x][1];
                dst_f[x] = cv::Vec2f(fx_v, fy_v);
                dst_wg[x] = oma * p_wf[x] + a * p_wc[x];

                const float fb_eff = oma * p_fbf[x] + a * p_fbc[x];
                const float err_eff = oma * p_ef[x] + a * p_ec[x];
                dst_fb[x] = fb_eff;
                dst_er[x] = err_eff;

                const float mx = static_cast<float>(x) + fx_v;
                const float my = fy + fy_v;
                if (mx < 0.0f || mx > max_x || my < 0.0f || my > max_y) {
                    dst_w[x] = 0.0f;
                    continue;
                }

                const float ex_fb = std::max(fb_eff - eff_fb_thresh, 0.0f);
                const float ex_st = std::max(err_eff - struct_thresh, 0.0f);
                dst_w[x] = std::exp(-(ex_fb * ex_fb) * inv_fb_sig2 - (ex_st * ex_st) * inv_st_sig2);
            }
        }
    });

    cv::GaussianBlur(w_raw, res.weight, cv::Size(0, 0), 1.2);
    cv::min(res.weight, 1.0, res.weight);
    cv::max(res.weight, 0.0, res.weight);
    if (cache) {
        cache->putHybrid(hyb_key, res);
    }
    return res;
}

/**
 * Symmetric-flicker weight rescue:
 * When a small fairy light turns completely OFF on `curr` and ON on both `prev1` & `next1`
 * (or vice versa), `err_eff` vs `curr` spikes even though optical flow is accurate.
 * Because `prev1` and `next1` agree with each other (`|warped_m1 - warped_p1|` is small)
 * while moving-object occlusions disagree on opposite sides of motion, rescuing weights
 * where `pair_agree` & FB-error are both low cleanly deflickers blinking ON/OFF bulbs
 * without introducing ghosting on moving people/objects.
 */
void rescueSymmetricFlickerWeights(
    HybridFlowResult& r_m1,
    HybridFlowResult& r_p1,
    float fb_thresh,
    float fb_sigma,
    float struct_thresh,
    float struct_sigma
) {
    const int fh = r_m1.flow.rows;
    const int fw = r_m1.flow.cols;
    const float fb_scale = std::clamp(static_cast<float>(fw) / 960.0f, 0.5f, 1.5f);
    const float eff_fb_thresh = fb_thresh * fb_scale;
    const float eff_fb_sigma = fb_sigma * fb_scale;
    const float fb_gate = eff_fb_thresh + 0.5f * eff_fb_sigma;

    cv::Mat pair_agree;
    cv::GaussianBlur(cv::abs(r_m1.warped_f32 - r_p1.warped_f32), pair_agree, cv::Size(5, 5), 1.0);

    const float inv_fb_sig2 = 1.0f / std::max(eff_fb_sigma * eff_fb_sigma, 1e-6f);
    const float inv_st_sig2 = 1.0f / std::max(struct_sigma * struct_sigma, 1e-6f);
    const float max_x = static_cast<float>(fw - 1);
    const float max_y = static_cast<float>(fh - 1);

    cv::Mat w_m1_raw(fh, fw, CV_32FC1);
    cv::Mat w_p1_raw(fh, fw, CV_32FC1);

    cv::parallel_for_(cv::Range(0, fh), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const cv::Vec2f* f1 = r_m1.flow.ptr<cv::Vec2f>(y);
            const cv::Vec2f* f2 = r_p1.flow.ptr<cv::Vec2f>(y);
            const float* fb1 = r_m1.fb_eff.ptr<float>(y);
            const float* fb2 = r_p1.fb_eff.ptr<float>(y);
            const float* er1 = r_m1.err_eff.ptr<float>(y);
            const float* er2 = r_p1.err_eff.ptr<float>(y);
            const float* pa  = pair_agree.ptr<float>(y);
            float* out1 = w_m1_raw.ptr<float>(y);
            float* out2 = w_p1_raw.ptr<float>(y);
            const float fy = static_cast<float>(y);

            for (int x = 0; x < fw; ++x) {
                const bool sym_ok = (fb1[x] <= fb_gate) && (fb2[x] <= fb_gate);
                const float e1 = sym_ok ? std::min(er1[x], pa[x]) : er1[x];
                const float e2 = sym_ok ? std::min(er2[x], pa[x]) : er2[x];

                const float mx1 = static_cast<float>(x) + f1[x][0];
                const float my1 = fy + f1[x][1];
                if (mx1 < 0.0f || mx1 > max_x || my1 < 0.0f || my1 > max_y) {
                    out1[x] = 0.0f;
                } else {
                    const float ex_fb = std::max(fb1[x] - eff_fb_thresh, 0.0f);
                    const float ex_st = std::max(e1 - struct_thresh, 0.0f);
                    out1[x] = std::exp(-(ex_fb * ex_fb) * inv_fb_sig2 - (ex_st * ex_st) * inv_st_sig2);
                }

                const float mx2 = static_cast<float>(x) + f2[x][0];
                const float my2 = fy + f2[x][1];
                if (mx2 < 0.0f || mx2 > max_x || my2 < 0.0f || my2 > max_y) {
                    out2[x] = 0.0f;
                } else {
                    const float ex_fb = std::max(fb2[x] - eff_fb_thresh, 0.0f);
                    const float ex_st = std::max(e2 - struct_thresh, 0.0f);
                    out2[x] = std::exp(-(ex_fb * ex_fb) * inv_fb_sig2 - (ex_st * ex_st) * inv_st_sig2);
                }
            }
        }
    });

    // Write into fresh Mats so cached HybridFlowResult weights are never mutated in-place
    cv::Mat rescued_m1, rescued_p1;
    cv::GaussianBlur(w_m1_raw, rescued_m1, cv::Size(0, 0), 1.2);
    cv::min(rescued_m1, 1.0, rescued_m1);
    cv::max(rescued_m1, 0.0, rescued_m1);
    r_m1.weight = rescued_m1;

    cv::GaussianBlur(w_p1_raw, rescued_p1, cv::Size(0, 0), 1.2);
    cv::min(rescued_p1, 1.0, rescued_p1);
    cv::max(rescued_p1, 0.0, rescued_p1);
    r_p1.weight = rescued_p1;
}

/**
 * Fast 2-hop flow composition: F(t -> t±2) = F(t -> t±1) + warp(F(t±1 -> t±2)).
 * Reuses cached adjacent flows so 5-frame Heavy mode still runs only 1 new DIS pair per playback frame,
 * then verifies structural agreement directly against `nbr2_g.fine` so occlusions/cuts cleanly zero out.
 */
HybridFlowResult composeSecondHopFlowAndWeight(
    const HybridFlowResult& r_step1,
    const HybridFlowResult& r_step2,
    const FlowGrays& curr_g,
    const FlowGrays& nbr2_g,
    const cv::Mat& gx,
    const cv::Mat& gy,
    float struct_thresh,
    float struct_sigma
) {
    const int fh = curr_g.fine.rows;
    const int fw = curr_g.fine.cols;

    std::vector<cv::Mat> ch1(2), ch2(2);
    cv::split(r_step1.flow, ch1);
    cv::split(r_step2.flow, ch2);

    cv::Mat map1_x = gx + ch1[0];
    cv::Mat map1_y = gy + ch1[1];

    cv::Mat f2x_w, f2y_w, w2_step;
    cv::remap(ch2[0], f2x_w, map1_x, map1_y, cv::INTER_LINEAR, cv::BORDER_CONSTANT, cv::Scalar(0));
    cv::remap(ch2[1], f2y_w, map1_x, map1_y, cv::INTER_LINEAR, cv::BORDER_CONSTANT, cv::Scalar(0));
    cv::remap(r_step2.weight, w2_step, map1_x, map1_y, cv::INTER_LINEAR, cv::BORDER_CONSTANT, cv::Scalar(0));

    cv::Mat comp_fx = ch1[0] + f2x_w;
    cv::Mat comp_fy = ch1[1] + f2y_w;

    cv::Mat map2_x = gx + comp_fx;
    cv::Mat map2_y = gy + comp_fy;

    cv::Mat w_nbr2_u8, curr_f32, w_nbr2_f32, err2;
    cv::remap(nbr2_g.fine, w_nbr2_u8, map2_x, map2_y, cv::INTER_LINEAR, cv::BORDER_REPLICATE);
    curr_g.fine.convertTo(curr_f32, CV_32FC1);
    w_nbr2_u8.convertTo(w_nbr2_f32, CV_32FC1);
    cv::GaussianBlur(cv::abs(curr_f32 - w_nbr2_f32), err2, cv::Size(5, 5), 1.0);

    HybridFlowResult res;
    res.flow.create(fh, fw, CV_32FC2);
    cv::Mat w_raw(fh, fw, CV_32FC1);

    const float inv_st_sig2 = 1.0f / std::max(struct_sigma * struct_sigma, 1e-6f);
    const float max_x = static_cast<float>(fw - 1);
    const float max_y = static_cast<float>(fh - 1);

    cv::parallel_for_(cv::Range(0, fh), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const float* p_fx = comp_fx.ptr<float>(y);
            const float* p_fy = comp_fy.ptr<float>(y);
            const float* p_w1 = r_step1.weight.ptr<float>(y);
            const float* p_w2 = w2_step.ptr<float>(y);
            const float* p_e2 = err2.ptr<float>(y);
            cv::Vec2f* dst_f = res.flow.ptr<cv::Vec2f>(y);
            float* dst_w = w_raw.ptr<float>(y);
            const float fy = static_cast<float>(y);

            for (int x = 0; x < fw; ++x) {
                const float fx_v = p_fx[x];
                const float fy_v = p_fy[x];
                dst_f[x] = cv::Vec2f(fx_v, fy_v);

                const float mx = static_cast<float>(x) + fx_v;
                const float my = fy + fy_v;
                if (mx < 0.0f || mx > max_x || my < 0.0f || my > max_y) {
                    dst_w[x] = 0.0f;
                    continue;
                }

                const float ex_st = std::max(p_e2[x] - struct_thresh, 0.0f);
                const float st_w = std::exp(-(ex_st * ex_st) * inv_st_sig2);
                dst_w[x] = std::clamp(p_w1[x] * p_w2[x] * st_w, 0.0f, 1.0f);
            }
        }
    });

    cv::GaussianBlur(w_raw, res.weight, cv::Size(0, 0), 1.2);
    cv::min(res.weight, 1.0, res.weight);
    cv::max(res.weight, 0.0, res.weight);
    return res;
}

cv::Mat packFlowWeight(const cv::Mat& flow, const cv::Mat& weight, float scale_x, float scale_y) {
    const int h = flow.rows;
    const int w = flow.cols;
    cv::Mat packed(h, w, CV_32FC4);
    cv::parallel_for_(cv::Range(0, h), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const cv::Vec2f* pf = flow.ptr<cv::Vec2f>(y);
            const float* pw = weight.ptr<float>(y);
            cv::Vec4f* dst = packed.ptr<cv::Vec4f>(y);
            for (int x = 0; x < w; ++x) {
                dst[x] = cv::Vec4f(pf[x][0] * scale_x, pf[x][1] * scale_y, pw[x], 0.0f);
            }
        }
    });
    return packed;
}

cv::Mat warpRGBA32F(
    const cv::Mat& src_rgba,
    const cv::Mat& flow_small,
    float deadzone_px
) {
    const int h = src_rgba.rows;
    const int w = src_rgba.cols;
    const float sx = static_cast<float>(w) / static_cast<float>(flow_small.cols);
    const float sy = static_cast<float>(h) / static_cast<float>(flow_small.rows);

    std::vector<cv::Mat> ch(2);
    cv::split(flow_small, ch);

    cv::Mat fx, fy;
    if (flow_small.cols != w || flow_small.rows != h) {
        cv::resize(ch[0], fx, cv::Size(w, h), 0, 0, cv::INTER_LINEAR);
        cv::resize(ch[1], fy, cv::Size(w, h), 0, 0, cv::INTER_LINEAR);
    } else {
        fx = ch[0];
        fy = ch[1];
    }

    const float dz2 = deadzone_px * deadzone_px;
    cv::Mat map_x(h, w, CV_32FC1);
    cv::Mat map_y(h, w, CV_32FC1);

    cv::parallel_for_(cv::Range(0, h), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const float* pfx = fx.ptr<float>(y);
            const float* pfy = fy.ptr<float>(y);
            float* pmx = map_x.ptr<float>(y);
            float* pmy = map_y.ptr<float>(y);
            const float by = static_cast<float>(y);
            for (int x = 0; x < w; ++x) {
                float vx = pfx[x] * sx;
                float vy = pfy[x] * sy;
                if (dz2 > 0.0f && (vx * vx + vy * vy) < dz2) {
                    vx = 0.0f;
                    vy = 0.0f;
                }
                pmx[x] = static_cast<float>(x) + vx;
                pmy[x] = by + vy;
            }
        }
    });

    // Crisp bicubic warp (matches Catmull-Rom GPU backend)
    cv::Mat warped;
    cv::remap(src_rgba, warped, map_x, map_y, cv::INTER_CUBIC, cv::BORDER_REPLICATE);
    return warped;
}

cv::Mat buildSmoothedLowFreq(const cv::Mat& rgba32f, int low_w, int low_h) {
    cv::Mat low;
    cv::resize(rgba32f, low, cv::Size(low_w, low_h), 0, 0, cv::INTER_AREA);
    // 5-tap separable binomial Gaussian [1, 4, 6, 4, 1]/16 (exact match to GPU shaders)
    cv::Mat k = (cv::Mat_<float>(1, 5) << 0.0625f, 0.25f, 0.375f, 0.25f, 0.0625f);
    cv::Mat blurred;
    cv::sepFilter2D(low, blurred, CV_32FC4, k, k, cv::Point(-1, -1), 0.0, cv::BORDER_REPLICATE);
    return blurred;
}

inline cv::Vec3f sampleBilinearVec3(const cv::Mat& buf4, float u, float v) {
    const int fw = buf4.cols;
    const int fh = buf4.rows;
    const float x = std::clamp(u * static_cast<float>(fw) - 0.5f, 0.0f, static_cast<float>(fw - 1));
    const float y = std::clamp(v * static_cast<float>(fh) - 0.5f, 0.0f, static_cast<float>(fh - 1));
    const int x0 = static_cast<int>(std::floor(x));
    const int y0 = static_cast<int>(std::floor(y));
    const int x1 = std::min(x0 + 1, fw - 1);
    const int y1 = std::min(y0 + 1, fh - 1);
    const float wx = x - static_cast<float>(x0);
    const float wy = y - static_cast<float>(y0);

    const cv::Vec4f* r0 = buf4.ptr<cv::Vec4f>(y0);
    const cv::Vec4f* r1 = buf4.ptr<cv::Vec4f>(y1);
    const cv::Vec4f& v00 = r0[x0];
    const cv::Vec4f& v10 = r0[x1];
    const cv::Vec4f& v01 = r1[x0];
    const cv::Vec4f& v11 = r1[x1];

    const float omx = 1.0f - wx;
    const float omy = 1.0f - wy;
    cv::Vec3f out;
    for (int c = 0; c < 3; ++c) {
        const float top = omx * v00[c] + wx * v10[c];
        const float bot = omx * v01[c] + wx * v11[c];
        out[c] = omy * top + wy * bot;
    }
    return out;
}

} // namespace

ComputedFlowMaps computeFlowMapsFromLuma(
    const LumaWindow& win,
    int full_w,
    int full_h,
    const DeflickerParams& params,
    DeflickerCache* cache
) {
    ComputedFlowMaps out;
    if (win.curr.empty()) return out;

    const int fw = win.curr.cols;
    const int fh = win.curr.rows;
    out.flow_w = fw;
    out.flow_h = fh;

    out.has_m1 = !win.prev1.empty() && win.prev1.size() == win.curr.size();
    out.has_p1 = !win.next1.empty() && win.next1.size() == win.curr.size();
    const bool want_heavy = (params.mode == FlickerMode::Heavy);
    const bool can_m2 = want_heavy && out.has_m1 && !win.prev2.empty() && win.prev2.size() == win.curr.size();
    const bool can_p2 = want_heavy && out.has_p1 && !win.next2.empty() && win.next2.size() == win.curr.size();
    if (!out.has_m1 && !out.has_p1) return out;

    auto getGrays = [&](const cv::Mat& luma) -> std::pair<FlowGrays, uint64_t> {
        uint64_t lh = hashLuma32F(luma);
        uint64_t key = fnvMix(fnvMix(lh, static_cast<uint64_t>(fw)), static_cast<uint64_t>(fh));
        FlowGrays g;
        if (cache && cache->getGray(key, g)) {
            return {g, lh};
        }
        g = computeFlowGrays(luma);
        if (cache) cache->putGray(key, g);
        return {g, lh};
    };

    cv::Mat gx_f, gy_f;
    buildMeshgrid(fw, fh, gx_f, gy_f);

    auto [g_curr, h_curr] = getGrays(win.curr);
    const float sx = static_cast<float>(full_w) / static_cast<float>(fw);
    const float sy = static_cast<float>(full_h) / static_cast<float>(fh);

    HybridFlowResult r_m1, r_p1;
    FlowGrays g_m1, g_p1;
    uint64_t h_m1 = 0, h_p1 = 0;

    if (out.has_m1) {
        std::tie(g_m1, h_m1) = getGrays(win.prev1);
        r_m1 = computeHybridFlowAndWeight(
            g_curr, h_curr, g_m1, h_m1, cache, gx_f, gy_f,
            params.fb_thresh, params.fb_sigma, params.struct_thresh, params.struct_sigma
        );
    }
    if (out.has_p1) {
        std::tie(g_p1, h_p1) = getGrays(win.next1);
        r_p1 = computeHybridFlowAndWeight(
            g_curr, h_curr, g_p1, h_p1, cache, gx_f, gy_f,
            params.fb_thresh, params.fb_sigma, params.struct_thresh, params.struct_sigma
        );
    }
    if (out.has_m1 && out.has_p1) {
        rescueSymmetricFlickerWeights(
            r_m1, r_p1, params.fb_thresh, params.fb_sigma, params.struct_thresh, params.struct_sigma
        );
    }

    if (out.has_m1) {
        out.m1_fw = packFlowWeight(r_m1.flow, r_m1.weight, sx, sy);
        if (can_m2) {
            auto [g_m2, h_m2] = getGrays(win.prev2);
            HybridFlowResult r_m1_m2 = computeHybridFlowAndWeight(
                g_m1, h_m1, g_m2, h_m2, cache, gx_f, gy_f,
                params.fb_thresh, params.fb_sigma, params.struct_thresh, params.struct_sigma
            );
            HybridFlowResult r_m2 = composeSecondHopFlowAndWeight(
                r_m1, r_m1_m2, g_curr, g_m2, gx_f, gy_f,
                params.struct_thresh, params.struct_sigma
            );
            out.m2_fw = packFlowWeight(r_m2.flow, r_m2.weight, sx, sy);
            out.has_m2 = true;
        }
    }
    if (out.has_p1) {
        out.p1_fw = packFlowWeight(r_p1.flow, r_p1.weight, sx, sy);
        if (can_p2) {
            auto [g_p2, h_p2] = getGrays(win.next2);
            HybridFlowResult r_p1_p2 = computeHybridFlowAndWeight(
                g_p1, h_p1, g_p2, h_p2, cache, gx_f, gy_f,
                params.fb_thresh, params.fb_sigma, params.struct_thresh, params.struct_sigma
            );
            HybridFlowResult r_p2 = composeSecondHopFlowAndWeight(
                r_p1, r_p1_p2, g_curr, g_p2, gx_f, gy_f,
                params.struct_thresh, params.struct_sigma
            );
            out.p2_fw = packFlowWeight(r_p2.flow, r_p2.weight, sx, sy);
            out.has_p2 = true;
        }
    }
    return out;
}

cv::Mat processFrame(
    const TemporalWindow& win,
    const DeflickerParams& params,
    DeflickerCache* cache
) {
    if (win.curr.empty()) return cv::Mat();
    if (params.strength <= 1e-5f) return win.curr.clone();

    const int h = win.curr.rows;
    const int w = win.curr.cols;

    const bool has_m1 = !win.prev1.empty() && win.prev1.size() == win.curr.size();
    const bool has_p1 = !win.next1.empty() && win.next1.size() == win.curr.size();
    if (!has_m1 && !has_p1) return win.curr.clone();

    const bool want_heavy = (params.mode == FlickerMode::Heavy);
    const bool has_m2 = want_heavy && has_m1 && !win.prev2.empty() && win.prev2.size() == win.curr.size();
    const bool has_p2 = want_heavy && has_p1 && !win.next2.empty() && win.next2.size() == win.curr.size();

    int flow_w = 0, flow_h = 0;
    computeFlowDims(w, h, params.flow_width, flow_w, flow_h);

    auto getGraysCPU = [&](const cv::Mat& rgba) -> std::pair<FlowGrays, uint64_t> {
        uint64_t fh_hash = hashRGBA32F(rgba);
        uint64_t key = fnvMix(fnvMix(fh_hash, static_cast<uint64_t>(flow_w)), static_cast<uint64_t>(flow_h));
        FlowGrays g;
        if (cache && cache->getGray(key, g)) {
            return {g, fh_hash};
        }
        cv::Mat luma = downsampleRGBAToLuma32F(rgba, flow_w, flow_h);
        g = computeFlowGrays(luma);
        if (cache) cache->putGray(key, g);
        return {g, fh_hash};
    };

    cv::Mat gx_f, gy_f;
    buildMeshgrid(flow_w, flow_h, gx_f, gy_f);

    auto [g_curr, h_curr] = getGraysCPU(win.curr);

    struct WeightedFrame {
        cv::Mat rgba;
        cv::Mat weight;
    };
    std::vector<WeightedFrame> nbrs;
    nbrs.reserve(4);

    auto pushNeighbor = [&](const cv::Mat& src_rgba, const HybridFlowResult& r) {
        cv::Mat w_full;
        cv::resize(r.weight, w_full, cv::Size(w, h), 0, 0, cv::INTER_LINEAR);
        nbrs.push_back({warpRGBA32F(src_rgba, r.flow, params.deadzone_px), w_full});
    };

    HybridFlowResult r_m1, r_p1;
    FlowGrays g_m1, g_p1;
    uint64_t h_m1 = 0, h_p1 = 0;

    if (has_m1) {
        std::tie(g_m1, h_m1) = getGraysCPU(win.prev1);
        r_m1 = computeHybridFlowAndWeight(
            g_curr, h_curr, g_m1, h_m1, cache, gx_f, gy_f,
            params.fb_thresh, params.fb_sigma, params.struct_thresh, params.struct_sigma
        );
    }
    if (has_p1) {
        std::tie(g_p1, h_p1) = getGraysCPU(win.next1);
        r_p1 = computeHybridFlowAndWeight(
            g_curr, h_curr, g_p1, h_p1, cache, gx_f, gy_f,
            params.fb_thresh, params.fb_sigma, params.struct_thresh, params.struct_sigma
        );
    }
    if (has_m1 && has_p1) {
        rescueSymmetricFlickerWeights(
            r_m1, r_p1, params.fb_thresh, params.fb_sigma, params.struct_thresh, params.struct_sigma
        );
    }

    if (has_m1) {
        pushNeighbor(win.prev1, r_m1);
        if (has_m2) {
            auto [g_m2, h_m2] = getGraysCPU(win.prev2);
            HybridFlowResult r_m1_m2 = computeHybridFlowAndWeight(
                g_m1, h_m1, g_m2, h_m2, cache, gx_f, gy_f,
                params.fb_thresh, params.fb_sigma, params.struct_thresh, params.struct_sigma
            );
            HybridFlowResult r_m2 = composeSecondHopFlowAndWeight(
                r_m1, r_m1_m2, g_curr, g_m2, gx_f, gy_f,
                params.struct_thresh, params.struct_sigma
            );
            pushNeighbor(win.prev2, r_m2);
        }
    }
    if (has_p1) {
        pushNeighbor(win.next1, r_p1);
        if (has_p2) {
            auto [g_p2, h_p2] = getGraysCPU(win.next2);
            HybridFlowResult r_p1_p2 = computeHybridFlowAndWeight(
                g_p1, h_p1, g_p2, h_p2, cache, gx_f, gy_f,
                params.fb_thresh, params.fb_sigma, params.struct_thresh, params.struct_sigma
            );
            HybridFlowResult r_p2 = composeSecondHopFlowAndWeight(
                r_p1, r_p1_p2, g_curr, g_p2, gx_f, gy_f,
                params.struct_thresh, params.struct_sigma
            );
            pushNeighbor(win.next2, r_p2);
        }
    }

    // Pass 1: Motion-compensated temporal average D
    cv::Mat deflick(h, w, CV_32FC4);
    const float strength = std::clamp(params.strength, 0.0f, 1.0f);
    const float keep_sharp = std::clamp(params.keep_sharpness, 0.0f, 1.0f);
    const size_t n_nbrs = nbrs.size();

    cv::parallel_for_(cv::Range(0, h), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const cv::Vec4f* p_curr = win.curr.ptr<cv::Vec4f>(y);
            cv::Vec4f* p_def = deflick.ptr<cv::Vec4f>(y);

            const cv::Vec4f* p_nbr[4];
            const float* p_nw[4];
            for (size_t k = 0; k < n_nbrs; ++k) {
                p_nbr[k] = nbrs[k].rgba.ptr<cv::Vec4f>(y);
                p_nw[k] = nbrs[k].weight.ptr<float>(y);
            }

            for (int x = 0; x < w; ++x) {
                const cv::Vec4f c = p_curr[x];
                float r = c[0], g = c[1], b = c[2], den = 1.0f;
                for (size_t k = 0; k < n_nbrs; ++k) {
                    const float wk = p_nw[k][x];
                    const cv::Vec4f& nk = p_nbr[k][x];
                    r += wk * nk[0];
                    g += wk * nk[1];
                    b += wk * nk[2];
                    den += wk;
                }
                const float inv_den = 1.0f / std::max(den, 1e-6f);
                p_def[x] = cv::Vec4f(r * inv_den, g * inv_den, b * inv_den, c[3]);
            }
        }
    });

    if (keep_sharp <= 1e-4f) {
        const float inv_strength = 1.0f - strength;
        cv::parallel_for_(cv::Range(0, h), [&](const cv::Range& range) {
            for (int y = range.start; y < range.end; ++y) {
                const cv::Vec4f* p_curr = win.curr.ptr<cv::Vec4f>(y);
                cv::Vec4f* p_def = deflick.ptr<cv::Vec4f>(y);
                for (int x = 0; x < w; ++x) {
                    const cv::Vec4f& c = p_curr[x];
                    const cv::Vec4f& d = p_def[x];
                    p_def[x] = cv::Vec4f(
                        inv_strength * c[0] + strength * d[0],
                        inv_strength * c[1] + strength * d[1],
                        inv_strength * c[2] + strength * d[2],
                        c[3]
                    );
                }
            }
        });
        return deflick;
    }

    // Pass 2: Illumination-ratio detail preservation + pulsing bulb protection
    int low_w = 0, low_h = 0;
    computeLowFreqDims(w, h, low_w, low_h);

    cv::Mat low_c, low_d;
    cv::parallel_for_(cv::Range(0, 2), [&](const cv::Range& r) {
        for (int i = r.start; i < r.end; ++i) {
            if (i == 0) low_c = buildSmoothedLowFreq(win.curr, low_w, low_h);
            else        low_d = buildSmoothedLowFreq(deflick, low_w, low_h);
        }
    });

    const float inv_w = 1.0f / static_cast<float>(w);
    const float inv_h = 1.0f / static_cast<float>(h);
    const float steady_scale = std::min(keep_sharp * 2.0f, 1.0f);

    cv::parallel_for_(cv::Range(0, h), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const cv::Vec4f* p_curr = win.curr.ptr<cv::Vec4f>(y);
            cv::Vec4f* p_def = deflick.ptr<cv::Vec4f>(y);
            const float v = (static_cast<float>(y) + 0.5f) * inv_h;

            for (int x = 0; x < w; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) * inv_w;
                const cv::Vec4f c = p_curr[x];
                const cv::Vec4f d = p_def[x];
                const cv::Vec3f lC = sampleBilinearVec3(low_c, u, v);
                const cv::Vec3f lD = sampleBilinearVec3(low_d, u, v);

                const float lumC  = std::max(0.2126f * c[0]  + 0.7152f * c[1]  + 0.0722f * c[2],  0.0f);
                const float lumD  = std::max(0.2126f * d[0]  + 0.7152f * d[1]  + 0.0722f * d[2],  0.0f);
                const float lumLC = std::max(0.2126f * lC[0] + 0.7152f * lC[1] + 0.0722f * lC[2], 0.0f);
                const float lumLD = std::max(0.2126f * lD[0] + 0.7152f * lD[1] + 0.0722f * lD[2], 0.0f);

                const float rLuma = std::clamp((lumLD + 0.04f) / (lumLC + 0.04f), 0.35f, 2.2f);
                float sr = lD[0] + (c[0] - lC[0]) * rLuma;
                float sg = lD[1] + (c[1] - lC[1]) * rLuma;
                float sb = lD[2] + (c[2] - lC[2]) * rLuma;
                sr = std::max(sr, std::min(std::min(c[0], d[0]), 0.0f));
                sg = std::max(sg, std::min(std::min(c[1], d[1]), 0.0f));
                sb = std::max(sb, std::min(std::min(c[2], d[2]), 0.0f));

                const float relFlicker = std::fabs(lumLD - lumLC) / (std::max(lumLD, lumLC) + 0.05f);
                const float hfDiff = std::fabs((lumC - lumLC) - (lumD - lumLD));

                const float bulbGeneral = smoothstepF(0.08f, 0.30f, relFlicker) * smoothstepF(0.05f, 0.18f, hfDiff);
                const float bulbOff = smoothstepF(0.08f, 0.22f, lumD - lumC)
                                    * smoothstepF(0.28f, 0.08f, lumC)
                                    * smoothstepF(0.012f, 0.065f, lumLD - lumLC);
                const float bulbOn  = smoothstepF(0.10f, 0.26f, lumC - lumD)
                                    * smoothstepF(0.45f, 0.85f, lumC)
                                    * smoothstepF(0.012f, 0.065f, lumLC - lumLD);
                const float bulbMask = std::clamp(std::max(bulbGeneral, std::max(bulbOff, bulbOn)), 0.0f, 1.0f);

                const float steadyArea = smoothstepF(0.035f, 0.008f, relFlicker)
                                       * smoothstepF(0.12f, 0.03f, std::fabs(lumC - lumD));
                const float effSharp = keep_sharp + (1.0f - keep_sharp) * (steadyArea * steady_scale);
                const float detailW = effSharp * (1.0f - bulbMask);

                const float fr = d[0] + (sr - d[0]) * detailW;
                const float fg = d[1] + (sg - d[1]) * detailW;
                const float fb = d[2] + (sb - d[2]) * detailW;

                p_def[x] = cv::Vec4f(
                    c[0] + (fr - c[0]) * strength,
                    c[1] + (fg - c[1]) * strength,
                    c[2] + (fb - c[2]) * strength,
                    c[3]
                );
            }
        }
    });

    return deflick;
}

} // namespace hybrid_deflicker
