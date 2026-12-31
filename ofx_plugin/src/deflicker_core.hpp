#pragma once

#include <opencv2/core.hpp>

#include <cstdint>
#include <list>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace hybrid_deflicker {

enum class FlickerMode : int {
    Normal = 0, // 3-frame [t-1, t, t+1]: best & sharpest for most LED / fairy lights
    Heavy  = 1, // 5-frame [t-2, t-1, t, t+1, t+2]: wider window for stubborn / slower flicker
};

/**
 * Configuration for Hybrid Fine + Half-Coarse Motion-Compensated Deflicker:
 *   - Normal (3-frame) or Heavy (5-frame with fast chained flow composition)
 *   - 640px Hybrid Fine DIS (sharp moving people/dogs) + Half-Res Coarse DIS (zero pavement blobs)
 *   - Illumination-ratio detail preservation + pulsing bulb protection (`keep_sharpness`)
 *   - Cached normalization & bidirectional optical flow for smooth 30+ fps live playback + export
 */
struct DeflickerParams {
    FlickerMode mode = FlickerMode::Normal;
    float strength = 1.0f;          // 0.0 (bypass) .. 1.0 (full deflicker)
    float keep_sharpness = 1.0f;    // 0.0 (pure temporal blend) .. 1.0 (max detail preservation)
    int flow_width = 640;           // Internal optimal working width (sharp + 35+ fps live on Metal)
    float fb_thresh = 0.9f;         // Forward-backward deadzone (calibrated at 960px, auto-scaled)
    float fb_sigma = 1.2f;          // Forward-backward rolloff sigma
    float struct_thresh = 12.0f;    // Fine structure residual tolerance
    float struct_sigma = 12.0f;     // Fine structure rolloff sigma
    float deadzone_px = 0.15f;      // Full-res subpixel motion deadzone
};

struct TemporalWindow {
    cv::Mat prev1;  // t - 1 (CV_32FC4 RGBA, empty if unavailable)
    cv::Mat curr;   // t     (CV_32FC4 RGBA, required)
    cv::Mat next1;  // t + 1 (CV_32FC4 RGBA, empty if unavailable)
    cv::Mat prev2;  // t - 2 (CV_32FC4 RGBA, optional, used in Heavy mode)
    cv::Mat next2;  // t + 2 (CV_32FC4 RGBA, optional, used in Heavy mode)
};

/**
 * Small GPU-downsampled (flow_w x flow_h) CV_32FC1 luma [0..255] window
 * passed from the Metal/OpenCL backend into the cached Hybrid DIS solver.
 */
struct LumaWindow {
    cv::Mat prev1;  // t - 1 (CV_32FC1, empty if unavailable)
    cv::Mat curr;   // t     (CV_32FC1, required)
    cv::Mat next1;  // t + 1 (CV_32FC1, empty if unavailable)
    cv::Mat prev2;  // t - 2 (CV_32FC1, optional, used in Heavy mode)
    cv::Mat next2;  // t + 2 (CV_32FC1, optional, used in Heavy mode)
};

struct FlowGrays {
    cv::Mat fine;         // CV_8UC1 at (flow_w x flow_h)
    cv::Mat coarse_half;  // CV_8UC1 at (flow_w/2 x flow_h/2)
};

/**
 * Packed flow+weight maps at (flow_w x flow_h), CV_32FC4 per neighbor:
 *   channel 0 = fx (already scaled to full-resolution pixels)
 *   channel 1 = fy (already scaled to full-resolution pixels)
 *   channel 2 = blend weight in [0, 1]
 *   channel 3 = 0
 */
struct ComputedFlowMaps {
    int flow_w = 0;
    int flow_h = 0;
    bool has_m1 = false;
    bool has_p1 = false;
    bool has_m2 = false;
    bool has_p2 = false;
    cv::Mat m1_fw;  // CV_32FC4 (t -> t-1)
    cv::Mat p1_fw;  // CV_32FC4 (t -> t+1)
    cv::Mat m2_fw;  // CV_32FC4 (t -> t-2, composed from t->t-1 and t-1->t-2)
    cv::Mat p2_fw;  // CV_32FC4 (t -> t+2, composed from t->t+1 and t+1->t+2)
};

struct FlowPairData {
    cv::Mat ff_ab;  // fine flow (flow_w x flow_h)
    cv::Mat ff_ba;
    cv::Mat fc_ab;  // coarse flow upscaled to (flow_w x flow_h)
    cv::Mat fc_ba;
};

struct HybridFlowResult {
    cv::Mat flow;        // CV_32FC2 at flow resolution
    cv::Mat weight;      // CV_32FC1 in [0, 1] at flow resolution
    cv::Mat warped_f32;  // CV_32FC1 warped neighbor fine-norm gray at flow resolution
    cv::Mat fb_eff;      // CV_32FC1 blended forward-backward error
    cv::Mat err_eff;     // CV_32FC1 blended structural error
};

/**
 * Thread-safe, content-hashed per-instance LRU cache for normalized pyramids,
 * bidirectional optical flows, and directed hybrid flow+weight results.
 */
class DeflickerCache {
public:
    static constexpr size_t kMaxGrays = 16;
    static constexpr size_t kMaxFlows = 16;
    static constexpr size_t kMaxHybrids = 16;

    bool getGray(uint64_t key, FlowGrays& out);
    void putGray(uint64_t key, const FlowGrays& val);

    bool getFlowPair(uint64_t key, FlowPairData& out);
    void putFlowPair(uint64_t key, const FlowPairData& val);

    bool getHybrid(uint64_t key, HybridFlowResult& out);
    void putHybrid(uint64_t key, const HybridFlowResult& val);

private:
    std::mutex mu_;
    std::list<std::pair<uint64_t, FlowGrays>> gray_list_;
    std::unordered_map<uint64_t, decltype(gray_list_)::iterator> gray_map_;

    std::list<std::pair<uint64_t, FlowPairData>> flow_list_;
    std::unordered_map<uint64_t, decltype(flow_list_)::iterator> flow_map_;

    std::list<std::pair<uint64_t, HybridFlowResult>> hybrid_list_;
    std::unordered_map<uint64_t, decltype(hybrid_list_)::iterator> hybrid_map_;
};

/** Compute flow dimensions (multiples of 4 so half-res coarse is always even). */
void computeFlowDims(int w, int h, int requested_flow_w, int& flow_w, int& flow_h);

/** Compute low-frequency illumination pyramid dimensions for detail preservation. */
void computeLowFreqDims(int w, int h, int& low_w, int& low_h);

/**
 * Compute packed flow+weight maps from small GPU-downsampled luma frames.
 * Uses DeflickerCache so playback only normalizes 1 new frame and computes 1 new flow pair per step
 * (even in 5-frame Heavy mode via chained adjacent flow composition!).
 */
ComputedFlowMaps computeFlowMapsFromLuma(
    const LumaWindow& win,
    int full_w,
    int full_h,
    const DeflickerParams& params,
    DeflickerCache* cache = nullptr
);

/**
 * Full CPU path (Windows, Linux, and non-GPU hosts): exact same algorithm & quality.
 */
cv::Mat processFrame(
    const TemporalWindow& win,
    const DeflickerParams& params,
    DeflickerCache* cache = nullptr
);

} // namespace hybrid_deflicker
