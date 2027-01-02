#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include "metal_backend.hpp"
#include "showcase_metal.hpp"
#include "cta_metal.hpp"
#include <opencv2/imgproc.hpp>

#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

bool runMetalEndToEndTest() {
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (!device) {
            std::cout << "SKIP: No Metal device available in current environment.\n";
            return true;
        }
        id<MTLCommandQueue> queue = [device newCommandQueue];
        if (!queue) return false;

        // 1. Accuracy test: Normal (3-frame) + tiny blinking fairy bulb + sharp moving object
        {
            const int W = 320, H = 240;
            const size_t bytes = static_cast<size_t>(W) * H * 4 * sizeof(float);
            const float phases[3] = {0.0f, 2.0943951f, 4.1887902f};

            id<MTLBuffer> srcBufs[3];
            for (int i = 0; i < 3; ++i) {
                float flicker = 1.0f + 0.30f * std::cos(phases[i]);
                cv::Mat m(H, W, CV_32FC4, cv::Scalar(0.15f * flicker, 0.14f * flicker, 0.10f * flicker, 1.0f));
                cv::rectangle(m, cv::Rect(30, 40, 100, 160),
                              cv::Scalar(0.75f * flicker, 0.72f * flicker, 0.60f * flicker, 1.0f), cv::FILLED);
                cv::rectangle(m, cv::Rect(255, 16, 48, 48), cv::Scalar(0.03f, 0.03f, 0.04f, 1.0f), cv::FILLED);
                float bulbVal = (i == 1) ? 0.05f : 0.95f;
                cv::rectangle(m, cv::Rect(277, 38, 4, 4),
                              cv::Scalar(bulbVal, bulbVal * 0.9f, bulbVal * 0.6f, 1.0f), cv::FILLED);
                int cx = 210 + (i - 1) * 6;
                cv::circle(m, cv::Point(cx, 120), 28, cv::Scalar(0.05f, 0.05f, 0.06f, 1.0f), cv::FILLED);
                cv::circle(m, cv::Point(cx, 120), 10, cv::Scalar(0.85f, 0.25f, 0.15f, 1.0f), cv::FILLED);
                srcBufs[i] = [device newBufferWithBytes:m.data length:bytes options:MTLResourceStorageModeShared];
            }
            id<MTLBuffer> dstBuf = [device newBufferWithLength:bytes options:MTLResourceStorageModeShared];

            hybrid_deflicker::MetalBufferDesc dPrev{srcBufs[0], W, H, W * 4};
            hybrid_deflicker::MetalBufferDesc dCurr{srcBufs[1], W, H, W * 4};
            hybrid_deflicker::MetalBufferDesc dNext{srcBufs[2], W, H, W * 4};
            hybrid_deflicker::MetalBufferDesc dDst{dstBuf, W, H, W * 4};

            hybrid_deflicker::DeflickerParams params;
            params.mode = hybrid_deflicker::FlickerMode::Normal;
            params.keep_sharpness = 1.0f;
            params.flow_width = 320;
            hybrid_deflicker::DeflickerCache cache;

            bool ok = hybrid_deflicker::runMetalDeflicker(
                queue, dDst, dCurr, &dPrev, &dNext, nullptr, nullptr, params, &cache
            );
            id<MTLCommandBuffer> syncCmd = [queue commandBuffer];
            [syncCmd commit];
            [syncCmd waitUntilCompleted];

            if (!ok) {
                std::cerr << "FAIL: runMetalDeflicker (Normal) returned false!\n";
                return false;
            }

            const float* out = static_cast<const float*>(dstBuf.contents);
            float boxR = out[(120 * W + 80) * 4 + 0];
            float bulbR = out[(40 * W + 279) * 4 + 0];
            float redR = out[(120 * W + 210) * 4 + 0];
            float redA = out[(120 * W + 210) * 4 + 3];
            std::cout << "METAL NORMAL: boxR=" << boxR << " (expected 0.75), tinyBulbR=" << bulbR
                      << ", movingRedR=" << redR << " (expected 0.85), alpha=" << redA << "\n";

            for (int i = 0; i < 3; ++i) [srcBufs[i] release];
            [dstBuf release];

            if (std::abs(boxR - 0.75f) > 0.015f || bulbR < 0.45f || redR < 0.78f || std::abs(redA - 1.0f) > 1e-4f) {
                std::cerr << "FAIL: Metal GPU Normal output mismatch!\n";
                return false;
            }
        }

        // 2. Accuracy test: Heavy (5-frame, 25fps in 60Hz exact null)
        {
            const int W = 320, H = 240;
            const size_t bytes = static_cast<size_t>(W) * H * 4 * sizeof(float);
            id<MTLBuffer> srcBufs[5];
            for (int i = 0; i < 5; ++i) {
                float phase = static_cast<float>(i) * (2.0f * 3.14159265f / 5.0f);
                float flicker = 1.0f + 0.30f * std::cos(phase);
                cv::Mat m(H, W, CV_32FC4, cv::Scalar(0.15f * flicker, 0.14f * flicker, 0.10f * flicker, 1.0f));
                cv::rectangle(m, cv::Rect(30, 40, 100, 160),
                              cv::Scalar(0.75f * flicker, 0.72f * flicker, 0.60f * flicker, 1.0f), cv::FILLED);
                int cx = 210 + (i - 2) * 5;
                cv::circle(m, cv::Point(cx, 120), 26, cv::Scalar(0.05f, 0.05f, 0.06f, 1.0f), cv::FILLED);
                cv::circle(m, cv::Point(cx, 120), 10, cv::Scalar(0.85f, 0.25f, 0.15f, 1.0f), cv::FILLED);
                srcBufs[i] = [device newBufferWithBytes:m.data length:bytes options:MTLResourceStorageModeShared];
            }
            id<MTLBuffer> dstBuf = [device newBufferWithLength:bytes options:MTLResourceStorageModeShared];

            hybrid_deflicker::MetalBufferDesc dP2{srcBufs[0], W, H, W * 4};
            hybrid_deflicker::MetalBufferDesc dP1{srcBufs[1], W, H, W * 4};
            hybrid_deflicker::MetalBufferDesc dCurr{srcBufs[2], W, H, W * 4};
            hybrid_deflicker::MetalBufferDesc dN1{srcBufs[3], W, H, W * 4};
            hybrid_deflicker::MetalBufferDesc dN2{srcBufs[4], W, H, W * 4};
            hybrid_deflicker::MetalBufferDesc dDst{dstBuf, W, H, W * 4};

            hybrid_deflicker::DeflickerParams params;
            params.mode = hybrid_deflicker::FlickerMode::Heavy;
            params.keep_sharpness = 1.0f;
            params.flow_width = 320;
            hybrid_deflicker::DeflickerCache cache;

            bool ok = hybrid_deflicker::runMetalDeflicker(
                queue, dDst, dCurr, &dP1, &dN1, &dP2, &dN2, params, &cache
            );
            id<MTLCommandBuffer> syncCmd = [queue commandBuffer];
            [syncCmd commit];
            [syncCmd waitUntilCompleted];

            const float* out = static_cast<const float*>(dstBuf.contents);
            float boxR = out[(120 * W + 80) * 4 + 0];
            float redR = out[(120 * W + 210) * 4 + 0];
            std::cout << "METAL HEAVY:  boxR=" << boxR << " (expected 0.75), movingRedR=" << redR << "\n";

            for (int i = 0; i < 5; ++i) [srcBufs[i] release];
            [dstBuf release];

            if (!ok || std::abs(boxR - 0.75f) > 0.02f || redR < 0.78f) {
                std::cerr << "FAIL: Metal GPU Heavy output mismatch!\n";
                return false;
            }
        }

        // 3. Real end-to-end Metal GPU benchmark at 1080p, Half-4K, and Full-4K Open-Gate
        auto benchMetal = [&](int BW, int BH, const char* label, hybrid_deflicker::FlickerMode mode) {
            const int N = 14;
            const size_t bSize = static_cast<size_t>(BW) * BH * 4 * sizeof(float);
            std::vector<id<MTLBuffer>> seq(N);
            for (int i = 0; i < N; ++i) {
                seq[i] = [device newBufferWithLength:bSize options:MTLResourceStorageModeShared];
                float* p = static_cast<float*>(seq[i].contents);
                std::memset(p, 0, bSize);
                for (int y = BH / 4; y < BH / 2; ++y) {
                    int x0 = (BW / 3) + i * 8;
                    for (int x = x0; x < x0 + 200; ++x) {
                        int idx = (y * BW + x) * 4;
                        p[idx] = 0.8f; p[idx+1] = 0.7f; p[idx+2] = 0.5f; p[idx+3] = 1.0f;
                    }
                }
            }
            id<MTLBuffer> outB = [device newBufferWithLength:bSize options:MTLResourceStorageModeShared];
            hybrid_deflicker::DeflickerParams bp;
            bp.mode = mode;
            bp.keep_sharpness = 1.0f;
            hybrid_deflicker::DeflickerCache bCache;

            const bool isHeavy = (mode == hybrid_deflicker::FlickerMode::Heavy);
            const int startIdx = isHeavy ? 2 : 1;
            const int endIdx = isHeavy ? (N - 2) : (N - 1);

            // Warm up first frame to measure steady-state timeline playback FPS
            {
                hybrid_deflicker::MetalBufferDesc dp1{seq[startIdx - 1], BW, BH, BW * 4};
                hybrid_deflicker::MetalBufferDesc dc{seq[startIdx],      BW, BH, BW * 4};
                hybrid_deflicker::MetalBufferDesc dn1{seq[startIdx + 1], BW, BH, BW * 4};
                hybrid_deflicker::MetalBufferDesc dp2 = isHeavy ? hybrid_deflicker::MetalBufferDesc{seq[startIdx - 2], BW, BH, BW * 4} : hybrid_deflicker::MetalBufferDesc{};
                hybrid_deflicker::MetalBufferDesc dn2 = isHeavy ? hybrid_deflicker::MetalBufferDesc{seq[startIdx + 2], BW, BH, BW * 4} : hybrid_deflicker::MetalBufferDesc{};
                hybrid_deflicker::MetalBufferDesc dd{outB, BW, BH, BW * 4};
                hybrid_deflicker::runMetalDeflicker(queue, dd, dc, &dp1, &dn1, isHeavy ? &dp2 : nullptr, isHeavy ? &dn2 : nullptr, bp, &bCache);
                id<MTLCommandBuffer> drain = [queue commandBuffer];
                [drain commit];
                [drain waitUntilCompleted];
            }

            auto t0 = std::chrono::steady_clock::now();
            int count = 0;
            for (int i = startIdx + 1; i < endIdx; ++i) {
                hybrid_deflicker::MetalBufferDesc dp1{seq[i - 1], BW, BH, BW * 4};
                hybrid_deflicker::MetalBufferDesc dc{seq[i],      BW, BH, BW * 4};
                hybrid_deflicker::MetalBufferDesc dn1{seq[i + 1], BW, BH, BW * 4};
                hybrid_deflicker::MetalBufferDesc dp2 = isHeavy ? hybrid_deflicker::MetalBufferDesc{seq[i - 2], BW, BH, BW * 4} : hybrid_deflicker::MetalBufferDesc{};
                hybrid_deflicker::MetalBufferDesc dn2 = isHeavy ? hybrid_deflicker::MetalBufferDesc{seq[i + 2], BW, BH, BW * 4} : hybrid_deflicker::MetalBufferDesc{};
                hybrid_deflicker::MetalBufferDesc dd{outB, BW, BH, BW * 4};
                hybrid_deflicker::runMetalDeflicker(queue, dd, dc, &dp1, &dn1, isHeavy ? &dp2 : nullptr, isHeavy ? &dn2 : nullptr, bp, &bCache);
                ++count;
            }
            id<MTLCommandBuffer> drain = [queue commandBuffer];
            [drain commit];
            [drain waitUntilCompleted];
            auto t1 = std::chrono::steady_clock::now();
            double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / count;
            std::cout << "METAL STEADY [" << (isHeavy ? "HEAVY 5-FRAME" : "NORMAL 3-FRAME") << "] "
                      << label << ": " << ms << " ms/frame (" << (1000.0 / ms) << " fps)\n";

            for (auto b : seq) [b release];
            [outB release];
        };

        benchMetal(1920, 1080, "1080p", hybrid_deflicker::FlickerMode::Normal);
        benchMetal(3840, 2880, "Full-4K (3840x2880)", hybrid_deflicker::FlickerMode::Normal);
        benchMetal(1920, 1080, "1080p", hybrid_deflicker::FlickerMode::Heavy);
        benchMetal(3840, 2880, "Full-4K (3840x2880)", hybrid_deflicker::FlickerMode::Heavy);

        // 4. Simple Showcase Metal GPU accuracy + 1080p/4K real-time benchmark
        {
            const int SW = 480, SH = 270;
            const size_t sBytes = static_cast<size_t>(SW) * SH * 4 * sizeof(float);
            cv::Mat m(SH, SW, CV_32FC4, cv::Scalar(0.18f, 0.45f, 0.85f, 1.0f));
            cv::rectangle(m, cv::Rect(60, 40, 360, 190), cv::Scalar(0.92f, 0.88f, 0.82f, 1.0f), cv::FILLED);
            cv::circle(m, cv::Point(SW / 2, SH / 2), 45, cv::Scalar(0.90f, 0.22f, 0.18f, 1.0f), cv::FILLED);

            // Convert top-down cv::Mat -> OpenFX bottom-up Metal buffer
            cv::Mat mBotUp;
            cv::flip(m, mBotUp, 0);
            id<MTLBuffer> scSrc = [device newBufferWithBytes:mBotUp.data length:sBytes options:MTLResourceStorageModeShared];
            id<MTLBuffer> scDst = [device newBufferWithLength:sBytes options:MTLResourceStorageModeShared];

            simple_showcase::ShowcaseParams sp;
            sp.background = simple_showcase::BackgroundStyle::AmbientBlur;
            sp.entrance = simple_showcase::EntranceStyle::SlideUp;
            sp.motion_blur = 0.65f;
            sp.anim_progress = 0.50f;
            sp.tilt_deg = -6.0f;
            sp.card_size = 0.84f;

            simple_showcase::MetalBufferDesc mdSrc{scSrc, SW, SH, SW * 4};
            simple_showcase::MetalBufferDesc mdDst{scDst, SW, SH, SW * 4};
            bool scOk = simple_showcase::runMetalShowcase(queue, mdDst, mdSrc, sp);
            cv::Mat cpuRef = simple_showcase::renderShowcaseCPU(m, sp);

            double maxDiff = 0.0;
            if (scOk) {
                const float* gpuOut = static_cast<const float*>(scDst.contents);
                for (int y = 0; y < SH; ++y) {
                    const cv::Vec4f* cRow = cpuRef.ptr<cv::Vec4f>(y);
                    const float* gRow = gpuOut + (SH - 1 - y) * SW * 4;
                    for (int x = 0; x < SW; ++x) {
                        for (int c = 0; c < 4; ++c) {
                            double d = std::abs(gRow[x * 4 + c] - cRow[x][c]);
                            if (d > maxDiff) maxDiff = d;
                        }
                    }
                }
            }
            std::cout << "METAL SHOWCASE (AmbientBlur + 7x MotionBlur + 3D Tilt): maxDiffVsCPU=" << maxDiff << "\n";
            [scSrc release];
            [scDst release];
            if (!scOk || maxDiff > 0.06) {
                std::cerr << "FAIL: Metal Simple Showcase accuracy mismatch!\n";
                return false;
            }

            // Steady-state 1080p + 4K benchmark (static & 7-sample motion blur)
            auto benchShowcase = [&](int BW, int BH, const char* label, float animP) {
                const size_t bSize = static_cast<size_t>(BW) * BH * 4 * sizeof(float);
                id<MTLBuffer> bSrc = [device newBufferWithLength:bSize options:MTLResourceStorageModeShared];
                id<MTLBuffer> bDst = [device newBufferWithLength:bSize options:MTLResourceStorageModeShared];
                float* p = static_cast<float*>(bSrc.contents);
                for (size_t i = 0; i < static_cast<size_t>(BW) * BH; ++i) {
                    p[i * 4 + 0] = 0.25f; p[i * 4 + 1] = 0.55f; p[i * 4 + 2] = 0.80f; p[i * 4 + 3] = 1.0f;
                }
                simple_showcase::ShowcaseParams bp;
                bp.background = simple_showcase::BackgroundStyle::AmbientBlur;
                bp.entrance = simple_showcase::EntranceStyle::SlideUp;
                bp.motion_blur = 0.65f;
                bp.anim_progress = animP;
                bp.tilt_deg = -6.0f;
                simple_showcase::MetalBufferDesc dS{bSrc, BW, BH, BW * 4};
                simple_showcase::MetalBufferDesc dD{bDst, BW, BH, BW * 4};
                simple_showcase::runMetalShowcase(queue, dD, dS, bp); // warm-up

                const int iters = 15;
                auto t0 = std::chrono::steady_clock::now();
                for (int i = 0; i < iters; ++i) {
                    simple_showcase::runMetalShowcase(queue, dD, dS, bp);
                }
                auto t1 = std::chrono::steady_clock::now();
                double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / iters;
                std::cout << "METAL SHOWCASE " << label << ": " << ms << " ms/frame (" << (1000.0 / ms) << " fps)\n";
                [bSrc release];
                [bDst release];
            };
            benchShowcase(1920, 1080, "1080p static", 1.0f);
            benchShowcase(1920, 1080, "1080p 7x motion-blur", 0.45f);
            benchShowcase(3840, 2160, "4K static", 1.0f);
            benchShowcase(3840, 2160, "4K 7x motion-blur", 0.45f);
        }

        // 5. Simple CTA Generator Metal GPU parity check
        {
            const int CW = 640, CH = 360;
            const size_t cBytes = static_cast<size_t>(CW) * CH * 4 * sizeof(float);
            id<MTLBuffer> cDst = [device newBufferWithLength:cBytes options:MTLResourceStorageModeShared];
            simple_cta::CtaParams cp;
            cp.social_template = simple_cta::CtaTemplate::YouTube;
            cp.theme = simple_cta::CtaTheme::Dark;
            cp.entrance = simple_cta::CtaEntrance::OutlineFill;
            cp.anim_progress = 1.0f;
            cp.like_anim_t = 0.14f;
            cp.action_anim_t = 0.18f;
            simple_cta::CtaCache cache;
            cv::Mat cpuRef = simple_cta::renderCtaCPU(CW, CH, cp, &cache);

            simple_cta::MetalBufferDesc dD{cDst, CW, CH, CW * 4};
            bool ctaOk = simple_cta::runMetalCta(queue, dD, cp, &cache);
            double maxDiff = 0.0;
            if (ctaOk) {
                const float* gpuOut = static_cast<const float*>(cDst.contents);
                for (int y = 0; y < CH; ++y) {
                    const cv::Vec4f* cRow = cpuRef.ptr<cv::Vec4f>(y);
                    const float* gRow = gpuOut + (CH - 1 - y) * CW * 4;
                    for (int x = 0; x < CW; ++x) {
                        for (int c = 0; c < 4; ++c) {
                            double d = std::abs(gRow[x * 4 + c] - cRow[x][c]);
                            if (d > maxDiff) maxDiff = d;
                        }
                    }
                }
            }
            std::cout << "METAL CALLTOACTION GENERATOR (YouTube Like+Sub Bursts): maxDiffVsCPU=" << maxDiff << "\n";
            [cDst release];
            if (!ctaOk || maxDiff > 0.015) {
                std::cerr << "FAIL: Metal Simple CTA accuracy mismatch!\n";
                return false;
            }
        }

        [queue release];
        [device release];
        std::cout << "PASS: Metal GPU shaders (Deflicker + Showcase + CTA) compiled & verified!\n";
        return true;
    }
}
