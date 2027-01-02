#pragma once

#include <opencv2/core.hpp>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace simple_outline {

enum class DrawOrder : int {
    AllTogether = 0,
    LeftToRight = 1,
    RightToLeft = 2,
};

enum class AnimationMode : int {
    InAndOut = 0,
    InOnly = 1,
    OutOnly = 2,
};

enum class OutlineColorMode : int {
    MatchOriginal = 0,
    CustomColor = 1,
};

enum class RemoveBgMode : int {
    Off = 0,
    AllMatching = 1,
    OuterOnly = 2,
};

struct OutlineParams {
    DrawOrder draw_order = DrawOrder::AllTogether;
    OutlineColorMode color_mode = OutlineColorMode::MatchOriginal;
    cv::Vec3f custom_color = cv::Vec3f(1.0f, 1.0f, 1.0f); // Straight RGB [0..1]
    float outline_width = 1.0f;                            // Pixels at 1080p scale
    RemoveBgMode remove_bg = RemoveBgMode::Off;            // Auto background removal mode
    bool drop_shadow = true;                               // Soft drop shadow behind outline & filled shape
    float progress = 1.0f;                                 // Overall animation progress [0..1]
};

struct TracedContour {
    std::vector<cv::Point2f> points;     // Closed smoothed contour in ROI coordinates
    std::vector<cv::Point> shift4_pts;   // Pre-scaled (x*16, y*16) points for zero-overhead drawing
    std::vector<float> cum_lengths;      // Cumulative arc lengths (size = points.size())
    float total_length = 0.0f;
    cv::Rect bbox;                       // Bounding box in full-frame coordinates
    cv::Vec3f sampled_color = cv::Vec3f(1.0f, 1.0f, 1.0f); // Straight RGB sampled from region
    int group_id = 0;                    // Fill group index (for per-shape staggered fill)
    float sort_key = 0.0f;               // Left-to-right reading-order key [0..1]
};

struct CachedAnalysis {
    uint64_t hash = 0;
    int width = 0;
    int height = 0;
    RemoveBgMode remove_bg = RemoveBgMode::Off;

    cv::Rect roi;                        // Tight foreground bounding box (padded)
    cv::Mat roi_straight_rgb;            // CV_32FC3 inside roi (straight RGB)
    cv::Mat roi_alpha;                   // CV_32FC1 inside roi ([0..1] clean foreground matte)
    cv::Mat roi_full_shadow;             // CV_8UC1 inside roi (precomputed drop shadow for filled state)
    cv::Mat roi_group_map;               // CV_16SC1 inside roi (-1 = background, >=0 = fill group)
    int num_groups = 0;
    std::vector<float> group_order;      // Normalized [0..1] reading order per fill group
    std::vector<TracedContour> contours; // All extracted silhouette + internal color contours
};

class OutlineCache {
public:
    std::shared_ptr<const CachedAnalysis> tryGet(uint64_t hash, int w, int h, RemoveBgMode remove_bg) const;
    void store(std::shared_ptr<const CachedAnalysis> analysis);
    void clear();

private:
    mutable std::mutex mutex_;
    std::shared_ptr<const CachedAnalysis> entry_;
};

// Hash input frame quickly (32x32 stride) so static logos/titles analyze once
uint64_t hashFrameRGBA32F(const cv::Mat& rgba32f);

// Analyze input RGBA32F (top-down) into cached contours & foreground matte
std::shared_ptr<const CachedAnalysis> analyzeFrameToCache(
    const cv::Mat& src_rgba32f,
    uint64_t hash,
    RemoveBgMode remove_bg
);

// Compute per-group fill factors [0..1], render animated premultiplied RGBA8 strokes directly
// into out_stroke_rgba8 (CV_8UC4 of size roi.height x roi.width), and optionally compute the
// unified drop shadow alpha mask into out_shadow_u8 (CV_8UC1 of size roi.height x roi.width)
// strictly behind both strokes and filled shape.
bool renderStrokesRGBA8(
    const CachedAnalysis& analysis,
    const OutlineParams& params,
    std::vector<float>& out_group_fill,
    cv::Mat& out_stroke_rgba8,
    cv::Rect& out_dirty_box,
    cv::Mat* out_shadow_u8 = nullptr,
    bool* out_has_shadow = nullptr
);

// Full CPU path (Windows/Linux/fallback): takes top-down RGBA32F input and outputs premultiplied RGBA32F
cv::Mat renderOutlineAndFill(
    const cv::Mat& src_rgba32f,
    const OutlineParams& params,
    OutlineCache* cache = nullptr
);

} // namespace simple_outline
