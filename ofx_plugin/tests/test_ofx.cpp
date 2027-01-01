#include "deflicker_core.hpp"
#include "outline_core.hpp"
#include "showcase_core.hpp"
#include "test_config.hpp"
#include "ofxCore.h"

#include <opencv2/imgproc.hpp>

#include <cmath>
#include <cstring>
#include <iostream>

#if defined(_WIN32) || defined(_WIN64)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
#else
  #include <dlfcn.h>
#endif

#ifdef __APPLE__
extern bool runMetalEndToEndTest();
#endif

static bool testSyntheticFlickerSharpnessAndHeavy() {
    const int W = 320, H = 240;

    // --- Test 1: 3-frame Normal mode (30fps in 50Hz) + sharp fine texture + tiny blinking fairy bulb ---
    {
        const float phases[3] = {0.0f, 2.0943951f, 4.1887902f};
        cv::Mat frames[3];
        for (int i = 0; i < 3; ++i) {
            float flicker = 1.0f + 0.30f * std::cos(phases[i]);
            frames[i] = cv::Mat(H, W, CV_32FC4, cv::Scalar(0.15f * flicker, 0.14f * flicker, 0.10f * flicker, 1.0f));
            // Large flickering box
            cv::rectangle(frames[i], cv::Rect(30, 40, 100, 160),
                          cv::Scalar(0.75f * flicker, 0.72f * flicker, 0.60f * flicker, 1.0f), cv::FILLED);
            // Tiny 4x4 blinking fairy-light bulb on dark night patch (OFF on curr, ON on prev/next)
            cv::rectangle(frames[i], cv::Rect(255, 16, 48, 48), cv::Scalar(0.03f, 0.03f, 0.04f, 1.0f), cv::FILLED);
            float bulbVal = (i == 1) ? 0.05f : 0.95f;
            cv::rectangle(frames[i], cv::Rect(277, 38, 4, 4),
                          cv::Scalar(bulbVal, bulbVal * 0.9f, bulbVal * 0.6f, 1.0f), cv::FILLED);
            // Sharp moving red circle (non-flickering)
            int cx = 210 + (i - 1) * 6;
            cv::circle(frames[i], cv::Point(cx, 120), 28, cv::Scalar(0.05f, 0.05f, 0.06f, 1.0f), cv::FILLED);
            cv::circle(frames[i], cv::Point(cx, 120), 10, cv::Scalar(0.85f, 0.25f, 0.15f, 1.0f), cv::FILLED);
        }

        hybrid_deflicker::TemporalWindow win{frames[0], frames[1], frames[2]};
        hybrid_deflicker::DeflickerParams params;
        params.mode = hybrid_deflicker::FlickerMode::Normal;
        params.keep_sharpness = 1.0f;
        params.flow_width = 320;

        cv::Mat out = hybrid_deflicker::processFrame(win, params);
        if (out.empty() || out.size() != win.curr.size() || out.type() != CV_32FC4) {
            std::cerr << "FAIL: invalid output dimensions/type\n";
            return false;
        }

        cv::Vec4f origBox = frames[1].at<cv::Vec4f>(120, 80);
        cv::Vec4f outBox = out.at<cv::Vec4f>(120, 80);
        float outErr = std::abs(outBox[0] - 0.75f);
        cv::Vec4f outBulb = out.at<cv::Vec4f>(40, 279);
        cv::Vec4f outRed = out.at<cv::Vec4f>(120, 210);

        std::cout << "CPU NORMAL: origBox=" << origBox[0] << ", deflickered=" << outBox[0]
                  << " (err=" << outErr << "), tinyBulbR=" << outBulb[0]
                  << ", movingRedR=" << outRed[0] << ", alpha=" << outRed[3] << "\n";

        if (outErr > 0.015f) {
            std::cerr << "FAIL: Normal mode flicker not cancelled!\n";
            return false;
        }
        if (outBulb[0] < 0.45f) {
            std::cerr << "FAIL: Tiny OFF-frame fairy bulb was not restored!\n";
            return false;
        }
        if (outRed[0] < 0.78f || std::abs(outRed[3] - 1.0f) > 1e-4f) {
            std::cerr << "FAIL: moving object smeared or alpha broken!\n";
            return false;
        }
    }

    // --- Test 2: 5-frame Heavy mode (25fps in 60Hz — 5-frame exact null!) ---
    {
        cv::Mat frames[5];
        for (int i = 0; i < 5; ++i) {
            float phase = static_cast<float>(i) * (2.0f * 3.14159265f / 5.0f);
            float flicker = 1.0f + 0.30f * std::cos(phase);
            frames[i] = cv::Mat(H, W, CV_32FC4, cv::Scalar(0.15f * flicker, 0.14f * flicker, 0.10f * flicker, 1.0f));
            cv::rectangle(frames[i], cv::Rect(30, 40, 100, 160),
                          cv::Scalar(0.75f * flicker, 0.72f * flicker, 0.60f * flicker, 1.0f), cv::FILLED);
            int cx = 210 + (i - 2) * 5;
            cv::circle(frames[i], cv::Point(cx, 120), 26, cv::Scalar(0.05f, 0.05f, 0.06f, 1.0f), cv::FILLED);
            cv::circle(frames[i], cv::Point(cx, 120), 10, cv::Scalar(0.85f, 0.25f, 0.15f, 1.0f), cv::FILLED);
        }

        hybrid_deflicker::TemporalWindow win{frames[1], frames[2], frames[3], frames[0], frames[4]};
        hybrid_deflicker::DeflickerParams params;
        params.mode = hybrid_deflicker::FlickerMode::Heavy;
        params.keep_sharpness = 1.0f;
        params.flow_width = 320;
        hybrid_deflicker::DeflickerCache cache;

        cv::Mat out = hybrid_deflicker::processFrame(win, params, &cache);
        cv::Vec4f outBox = out.at<cv::Vec4f>(120, 80);
        cv::Vec4f outRed = out.at<cv::Vec4f>(120, 210);
        float err5 = std::abs(outBox[0] - 0.75f);

        std::cout << "CPU HEAVY:  deflickered=" << outBox[0] << " (err=" << err5
                  << "), movingRedR=" << outRed[0] << "\n";
        if (err5 > 0.02f || outRed[0] < 0.78f) {
            std::cerr << "FAIL: Heavy 5-frame mode failed!\n";
            return false;
        }
    }

    std::cout << "PASS: CPU Normal + Heavy flicker cancellation, bulb protection & sharpness verified.\n";
    return true;
}

static bool testOutlineAndFill() {
    const int W = 480, H = 270;

    // 1. White-BG logo with enclosed white inner triangle (OuterOnly preserves inner triangle)
    cv::Mat yt(H, W, CV_32FC4, cv::Scalar(1.0f, 1.0f, 1.0f, 1.0f));
    cv::rectangle(yt, cv::Rect(110, 55, 260, 160), cv::Scalar(0.92f, 0.08f, 0.08f, 1.0f), cv::FILLED);
    std::vector<cv::Point> tri = {cv::Point(215, 95), cv::Point(215, 175), cv::Point(285, 135)};
    cv::fillConvexPoly(yt, tri, cv::Scalar(1.0f, 1.0f, 1.0f, 1.0f));

    simple_outline::OutlineCache cache;
    simple_outline::OutlineParams p;
    p.draw_order = simple_outline::DrawOrder::AllTogether;
    p.color_mode = simple_outline::OutlineColorMode::MatchOriginal;
    p.outline_width = 3.0f;
    p.remove_bg = simple_outline::RemoveBgMode::OuterOnly;
    p.progress = 1.0f;

    cv::Mat finalYt = simple_outline::renderOutlineAndFill(yt, p, &cache);
    if (finalYt.at<cv::Vec4f>(5, 5)[3] > 0.05f || finalYt.at<cv::Vec4f>(135, 240)[3] < 0.95f) {
        std::cerr << "FAIL: Outline OuterOnly white-BG test failed!\n";
        return false;
    }

    // 2. White-BG hollow ring (AllMatching punches out enclosed inner hole!)
    cv::Mat ring(H, W, CV_32FC4, cv::Scalar(1.0f, 1.0f, 1.0f, 1.0f));
    cv::circle(ring, cv::Point(W / 2, H / 2), 75, cv::Scalar(0.08f, 0.68f, 0.22f, 1.0f), 22, cv::LINE_AA);
    p.remove_bg = simple_outline::RemoveBgMode::AllMatching;
    p.progress = 1.0f;
    cv::Mat finalRing = simple_outline::renderOutlineAndFill(ring, p, &cache);
    if (finalRing.at<cv::Vec4f>(5, 5)[3] > 0.05f || finalRing.at<cv::Vec4f>(H / 2, W / 2)[3] > 0.05f) {
        std::cerr << "FAIL: Outline AllMatching enclosed hole test failed!\n";
        return false;
    }

    p.progress = 0.40f;
    cv::Mat midRing = simple_outline::renderOutlineAndFill(ring, p, &cache);
    int strokePx = 0;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (midRing.at<cv::Vec4f>(y, x)[3] > 0.25f) strokePx++;
        }
    }
    if (strokePx < 50) {
        std::cerr << "FAIL: Outline mid-draw produced too few stroke pixels (" << strokePx << ")!\n";
        return false;
    }

    std::cout << "PASS: Simple Outline & Fill (OuterOnly, AllMatching hole punch, animated strokes) verified.\n";
    return true;
}

static bool testShowcase() {
    const int W = 480, H = 270;
    cv::Mat src(H, W, CV_32FC4, cv::Scalar(0.18f, 0.45f, 0.85f, 1.0f));
    cv::rectangle(src, cv::Rect(60, 40, 360, 190), cv::Scalar(0.92f, 0.88f, 0.82f, 1.0f), cv::FILLED);
    cv::circle(src, cv::Point(W / 2, H / 2), 45, cv::Scalar(0.90f, 0.22f, 0.18f, 1.0f), cv::FILLED);

    // 1. Ambient Blur (opaque background + crisp card center)
    {
        simple_showcase::ShowcaseParams p;
        p.background = simple_showcase::BackgroundStyle::AmbientBlur;
        p.card_size = 0.84f;
        p.rounded_corners = 28.0f;
        p.border_width = 2.5f;
        p.anim_progress = 1.0f;
        cv::Mat out = simple_showcase::renderShowcaseCPU(src, p);
        cv::Vec4f corner = out.at<cv::Vec4f>(4, 4);
        cv::Vec4f center = out.at<cv::Vec4f>(H / 2, W / 2);
        if (corner[3] < 0.95f || center[0] < 0.75f || center[3] < 0.95f) {
            std::cerr << "FAIL: Showcase AmbientBlur test failed!\n";
            return false;
        }
    }

    // 2. Studio Dark vs Warm Gradient
    {
        simple_showcase::ShowcaseParams pDark;
        pDark.background = simple_showcase::BackgroundStyle::StudioDark;
        pDark.card_size = 0.75f;
        pDark.bg_dim = 0.20f;
        cv::Mat outDark = simple_showcase::renderShowcaseCPU(src, pDark);

        simple_showcase::ShowcaseParams pWarm = pDark;
        pWarm.background = simple_showcase::BackgroundStyle::WarmGradient;
        cv::Mat outWarm = simple_showcase::renderShowcaseCPU(src, pWarm);

        cv::Vec4f cDark = outDark.at<cv::Vec4f>(8, 8);
        cv::Vec4f cWarm = outWarm.at<cv::Vec4f>(8, 8);
        if (!(cDark[2] > cDark[0] && cWarm[0] > cWarm[2])) {
            std::cerr << "FAIL: Showcase StudioDark vs WarmGradient hue check failed!\n";
            return false;
        }
    }

    // 3. Transparent background + Crop + 3D Tilt + 7-sample Motion Blur
    {
        simple_showcase::ShowcaseParams p;
        p.background = simple_showcase::BackgroundStyle::Transparent;
        p.bg_dim = 0.0f;
        p.card_size = 0.78f;
        p.tilt_deg = -8.0f;
        p.crop_top = 0.10f;
        p.crop_bottom = 0.08f;
        p.anim_progress = 1.0f;
        cv::Mat outStatic = simple_showcase::renderShowcaseCPU(src, p);
        if (outStatic.at<cv::Vec4f>(2, 2)[3] > 0.05f || outStatic.at<cv::Vec4f>(H / 2, W / 2)[3] < 0.95f) {
            std::cerr << "FAIL: Showcase Transparent 0% dim alpha check failed!\n";
            return false;
        }

        // Verify 75% and 100% Background Dim alpha range
        p.bg_dim = 0.75f;
        cv::Mat outDim75 = simple_showcase::renderShowcaseCPU(src, p);
        if (std::abs(outDim75.at<cv::Vec4f>(2, 2)[3] - 0.75f) > 0.03f) {
            std::cerr << "FAIL: Showcase 75% Background Dim alpha check failed!\n";
            return false;
        }
        p.bg_dim = 1.0f;
        cv::Mat outDim100 = simple_showcase::renderShowcaseCPU(src, p);
        if (outDim100.at<cv::Vec4f>(2, 2)[3] < 0.98f) {
            std::cerr << "FAIL: Showcase 100% Background Dim alpha check failed!\n";
            return false;
        }
        p.bg_dim = 0.0f;

        p.entrance = simple_showcase::EntranceStyle::SlideUp;
        p.motion_blur = 0.75f;
        p.anim_progress = 0.45f;
        cv::Mat outAnim = simple_showcase::renderShowcaseCPU(src, p);
        bool finiteOk = true;
        int visiblePx = 0;
        for (int y = 0; y < H; ++y) {
            const cv::Vec4f* row = outAnim.ptr<cv::Vec4f>(y);
            for (int x = 0; x < W; ++x) {
                for (int c = 0; c < 4; ++c) {
                    if (!std::isfinite(row[x][c])) finiteOk = false;
                }
                if (row[x][3] > 0.25f) visiblePx++;
            }
        }
        if (!finiteOk || visiblePx < 5000) {
            std::cerr << "FAIL: Showcase 7-sample motion blur test failed!\n";
            return false;
        }
    }

    // 4. Outline & Fill frame animation (p=0.30 draws frame outline while card interior stays empty; p=1.0 fills card)
    {
        simple_showcase::ShowcaseParams p;
        p.background = simple_showcase::BackgroundStyle::Transparent;
        p.bg_dim = 0.0f;
        p.entrance = simple_showcase::EntranceStyle::OutlineFill;
        p.border_width = 4.0f;
        p.anim_progress = 0.30f;
        cv::Mat outTrace = simple_showcase::renderShowcaseCPU(src, p);
        float centerA = outTrace.at<cv::Vec4f>(H / 2, W / 2)[3];
        int borderPxDrawn = 0;
        for (int y = 0; y < H; ++y) {
            const cv::Vec4f* row = outTrace.ptr<cv::Vec4f>(y);
            for (int x = 0; x < W; ++x) {
                if (row[x][3] > 0.25f) borderPxDrawn++;
            }
        }
        if (centerA > 0.02f || borderPxDrawn < 150) {
            std::cerr << "FAIL: Showcase OutlineFill mid-trace test failed (centerA=" << centerA
                      << ", borderPx=" << borderPxDrawn << ")!\n";
            return false;
        }

        p.anim_progress = 1.0f;
        cv::Mat outFilled = simple_showcase::renderShowcaseCPU(src, p);
        if (outFilled.at<cv::Vec4f>(H / 2, W / 2)[3] < 0.95f) {
            std::cerr << "FAIL: Showcase OutlineFill filled test failed!\n";
            return false;
        }
    }

    std::cout << "PASS: Simple Showcase (AmbientBlur, StudioDark, WarmGradient, Transparent, 3D Tilt, Crop, MotionBlur, OutlineFill) verified.\n";
    return true;
}

static bool testOfxBinaryExports() {
#ifndef OFX_BINARY_PATH
    std::cerr << "OFX_BINARY_PATH not defined\n";
    return false;
#else
    const char* path = OFX_BINARY_PATH;
#if defined(_WIN32) || defined(_WIN64)
    HMODULE mod = LoadLibraryA(path);
    if (!mod) return false;
    auto getNum = reinterpret_cast<int (*)()>(GetProcAddress(mod, "OfxGetNumberOfPlugins"));
    auto getPlug = reinterpret_cast<OfxPlugin* (*)(int)>(GetProcAddress(mod, "OfxGetPlugin"));
#else
    void* mod = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!mod) {
        std::cerr << "FAIL: dlopen failed: " << dlerror() << "\n";
        return false;
    }
    auto getNum = reinterpret_cast<int (*)()>(dlsym(mod, "OfxGetNumberOfPlugins"));
    auto getPlug = reinterpret_cast<OfxPlugin* (*)(int)>(dlsym(mod, "OfxGetPlugin"));
#endif
    if (!getNum || !getPlug || getNum() != 3) {
        std::cerr << "FAIL: Expected 3 OFX plugins in Newb Editor Tools bundle, got "
                  << (getNum ? getNum() : -1) << "\n";
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        OfxPlugin* plug = getPlug(i);
        if (!plug || !plug->pluginIdentifier || !plug->mainEntry) return false;
        std::cout << "PASS: Loaded OFX plugin [" << i << "] '" << plug->pluginIdentifier
                  << "' v" << plug->pluginVersionMajor << "." << plug->pluginVersionMinor << "\n";
    }
#if defined(_WIN32) || defined(_WIN64)
    FreeLibrary(mod);
#else
    dlclose(mod);
#endif
    return true;
#endif
}

int main() {
    bool ok1 = testSyntheticFlickerSharpnessAndHeavy();
    bool ok2 = testOutlineAndFill();
    bool ok3 = testShowcase();
    bool ok4 = testOfxBinaryExports();
    bool ok5 = true;
#ifdef __APPLE__
    ok5 = runMetalEndToEndTest();
#endif
    return (ok1 && ok2 && ok3 && ok4 && ok5) ? 0 : 1;
}
