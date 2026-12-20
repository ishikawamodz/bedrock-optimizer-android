#include "bo/FrameTelemetry.hpp"
#include "bo/Version.hpp"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include <nlohmann/json.hpp>

namespace {

int gFailures = 0;

void expect(bool condition, const char* expr, int line) {
    if (!condition) {
        std::cerr << "FAIL [test_frame_telemetry.cpp:" << line << "]: " << expr << '\n';
        ++gFailures;
    }
}

bool approxEqual(double a, double b, double eps = 0.05) { return std::fabs(a - b) <= eps; }

#define BO_EXPECT(expr) expect((expr), #expr, __LINE__)

void testZeroAndSingleSampleSafety() {
    bo::FrameTelemetry telemetry;
    // Two-tier coexistence: eglSwapBuffers active at Lowest priority while glDraw* is yielded.
    telemetry.setRuntimeContext("client", false, true, false, true, false, 0);

    // 0 samples
    const auto s0 = telemetry.snapshot();
    BO_EXPECT(s0.sample_count == 0);
    BO_EXPECT(s0.total_presents == 0);
    BO_EXPECT(s0.avg_fps == 0.0);
    BO_EXPECT(s0.one_percent_low_fps == 0.0);
    BO_EXPECT(s0.avg_frame_ms == 0.0);
    BO_EXPECT(s0.p95_frame_ms == 0.0);
    BO_EXPECT(s0.p99_frame_ms == 0.0);
    BO_EXPECT(s0.max_frame_ms == 0.0);
    BO_EXPECT(s0.active_backend == bo::GraphicsBackend::Unknown);
    BO_EXPECT(s0.effective_profile == "client");
    BO_EXPECT(!s0.headless_active);
    BO_EXPECT(s0.headless_delay_remaining_seconds == 0);
    BO_EXPECT(s0.gles_hooks_yielded);
    BO_EXPECT(!s0.vulkan_hooks_active);
    BO_EXPECT(s0.egl_swap_hook_active);
    BO_EXPECT(!s0.gles_draw_hooks_active);
    BO_EXPECT(s0.gles_hooks_active); // true because egl_swap_hook_active is true

    // 1 present (0 frame deltas yet) -> zero-division safe
    telemetry.recordPresent(1'000'000'000LL, bo::GraphicsBackend::OpenGLES, "Rendering Pool(");
    const auto s1 = telemetry.snapshot();
    BO_EXPECT(s1.total_presents == 1);
    BO_EXPECT(s1.sample_count == 0);
    BO_EXPECT(s1.avg_fps == 0.0);
    BO_EXPECT(s1.one_percent_low_fps == 0.0);
    BO_EXPECT(s1.active_backend == bo::GraphicsBackend::OpenGLES);
    BO_EXPECT(s1.render_thread_name == "Rendering Pool(");

    // Non-positive delta ignored safely
    telemetry.recordPresent(1'000'000'000LL, bo::GraphicsBackend::OpenGLES, "Rendering Pool(");
    const auto sDup = telemetry.snapshot();
    BO_EXPECT(sDup.total_presents == 2);
    BO_EXPECT(sDup.sample_count == 0);
}

void testPercentilesAndOnePercentLow() {
    bo::FrameTelemetry telemetry;
    telemetry.setRuntimeContext("client", false, false, true, false, false, 0);

    // Record 101 presents -> 100 deltas:
    // 94 frames @ 10 ms, 5 frames @ 20 ms, 1 spike frame @ 100 ms.
    int64_t t = 10'000'000'000LL;
    telemetry.recordPresent(t, bo::GraphicsBackend::Vulkan, "bgfx-render");

    for (int i = 0; i < 94; ++i) {
        t += 10'000'000LL; // 10 ms
        telemetry.recordPresent(t, bo::GraphicsBackend::Vulkan, "bgfx-render", 2'000'000LL, false);
    }
    for (int i = 0; i < 5; ++i) {
        t += 20'000'000LL; // 20 ms
        telemetry.recordPresent(t, bo::GraphicsBackend::Vulkan, "bgfx-render", 0, false);
    }
    t += 100'000'000LL; // 100 ms spike
    telemetry.recordPresent(t, bo::GraphicsBackend::Vulkan, "bgfx-render", 0, true);

    telemetry.recordSkippedDrawCall(42);
    telemetry.recordSkippedDrawCall(8);

    const auto snap = telemetry.snapshot();
    BO_EXPECT(snap.sample_count == 100);
    BO_EXPECT(snap.total_presents == 101);
    BO_EXPECT(snap.skipped_draw_calls == 50);
    BO_EXPECT(snap.preview_frames_rendered == 1);
    BO_EXPECT(snap.total_paced_wait_ns == 94LL * 2'000'000LL);

    // Average frame time = (94*10 + 5*20 + 100) / 100 = 1140 / 100 = 11.4 ms -> 87.719 FPS
    BO_EXPECT(approxEqual(snap.avg_frame_ms, 11.4, 0.01));
    BO_EXPECT(approxEqual(snap.avg_fps, 1000.0 / 11.4, 0.05));
    // Nearest-rank p95 (95th of 100 = index 94) -> 20.0 ms
    BO_EXPECT(approxEqual(snap.p95_frame_ms, 20.0, 0.01));
    // Nearest-rank p99 (99th of 100 = index 98) -> 20.0 ms
    BO_EXPECT(approxEqual(snap.p99_frame_ms, 20.0, 0.01));
    // Max frame time -> 100.0 ms
    BO_EXPECT(approxEqual(snap.max_frame_ms, 100.0, 0.01));
    // 1% low of 100 frames = slowest 1 frame = 100 ms -> 10.0 FPS
    BO_EXPECT(approxEqual(snap.one_percent_low_fps, 10.0, 0.05));
    BO_EXPECT(snap.one_percent_low_fps <= snap.avg_fps);
}

void testRingBufferRollover() {
    bo::FrameTelemetry telemetry;

    // Seed with slow 100 ms frames, then overwrite entire ring (240 samples) with 16 ms frames.
    int64_t t = 1'000'000'000LL;
    telemetry.recordPresent(t, bo::GraphicsBackend::OpenGLES, "GLThread");

    for (std::size_t i = 0; i < 60; ++i) {
        t += 100'000'000LL;
        telemetry.recordPresent(t, bo::GraphicsBackend::OpenGLES, "GLThread");
    }
    for (std::size_t i = 0; i < bo::kTelemetryRingCapacity; ++i) {
        t += 16'000'000LL;
        telemetry.recordPresent(t, bo::GraphicsBackend::OpenGLES, "GLThread");
    }

    const auto snap = telemetry.snapshot();
    BO_EXPECT(snap.sample_count == bo::kTelemetryRingCapacity);
    BO_EXPECT(snap.total_presents == 1 + 60 + bo::kTelemetryRingCapacity);
    BO_EXPECT(approxEqual(snap.avg_frame_ms, 16.0, 0.01));
    BO_EXPECT(approxEqual(snap.max_frame_ms, 16.0, 0.01));
    BO_EXPECT(approxEqual(snap.avg_fps, 62.5, 0.05));
    BO_EXPECT(approxEqual(snap.one_percent_low_fps, 62.5, 0.05));
}

void testJsonFormattingAndAtomicWrite() {
    bo::FrameTelemetry telemetry;
    telemetry.setRuntimeContext("host", false, true, true, true, false, 18);
    telemetry.recordPresent(100'000'000LL, bo::GraphicsBackend::Vulkan, "MCPE-Render", 0, false);
    telemetry.recordPresent(200'000'000LL, bo::GraphicsBackend::Vulkan, "MCPE-Render", 95'000'000LL,
                            false);
    telemetry.recordSkippedDrawCall(1234);

    const auto delaySnap = telemetry.snapshot();
    BO_EXPECT(!delaySnap.headless_active);
    BO_EXPECT(delaySnap.headless_delay_remaining_seconds == 18);
    BO_EXPECT(delaySnap.egl_swap_hook_active);
    BO_EXPECT(!delaySnap.gles_draw_hooks_active);
    BO_EXPECT(delaySnap.gles_hooks_active);

    const std::string delaySummary = bo::formatTelemetrySummary(delaySnap);
    BO_EXPECT(delaySummary.find("headless=off") != std::string::npos);
    BO_EXPECT(delaySummary.find("headless_delay_s=18") != std::string::npos);
    BO_EXPECT(delaySummary.find("egl_swap=on") != std::string::npos);
    BO_EXPECT(delaySummary.find("gles_draw=off") != std::string::npos);
    BO_EXPECT(delaySummary.find("gles_yield=true") != std::string::npos);

    // Transition to active headless after delay completes.
    telemetry.setHeadlessState(true, 0);
    telemetry.setHostControlState(true, "manual");
    const auto snap = telemetry.snapshot();
    BO_EXPECT(snap.manual_blackout_requested);
    BO_EXPECT(snap.host_trigger_mode == "manual");
    const std::string summary = bo::formatTelemetrySummary(snap);
    BO_EXPECT(summary.find("backend=Vulkan") != std::string::npos);
    BO_EXPECT(summary.find("profile=host") != std::string::npos);
    BO_EXPECT(summary.find("trigger=manual") != std::string::npos);
    BO_EXPECT(summary.find("manual_blackout=on") != std::string::npos);
    BO_EXPECT(summary.find("headless=on") != std::string::npos);
    BO_EXPECT(summary.find("headless_delay_s=0") != std::string::npos);
    BO_EXPECT(summary.find("skipped_draws=1234") != std::string::npos);
    BO_EXPECT(summary.find("egl_swap=on") != std::string::npos);
    BO_EXPECT(summary.find("gles_draw=off") != std::string::npos);

    const std::string jsonStr = bo::formatTelemetryJson(snap, bo::kModVersion, 2);
    const auto parsed = nlohmann::json::parse(jsonStr);
    BO_EXPECT(parsed.at("mod_id") == "bedrock_optimizer");
    BO_EXPECT(parsed.at("mod_version") == std::string(bo::kModVersion));
    BO_EXPECT(parsed.at("effective_profile") == "host");
    BO_EXPECT(parsed.at("host_trigger_mode") == "manual");
    BO_EXPECT(parsed.at("manual_blackout_requested") == true);
    BO_EXPECT(parsed.at("headless_active") == true);
    BO_EXPECT(parsed.at("headless_delay_remaining_seconds") == 0);
    BO_EXPECT(parsed.at("active_backend") == "Vulkan");
    BO_EXPECT(parsed.at("render_thread_name") == "MCPE-Render");
    BO_EXPECT(parsed.at("hooks").at("vulkan_hooks_active") == true);
    BO_EXPECT(parsed.at("hooks").at("gles_hooks_active") == true);
    BO_EXPECT(parsed.at("hooks").at("egl_swap_hook_active") == true);
    BO_EXPECT(parsed.at("hooks").at("gles_draw_hooks_active") == false);
    BO_EXPECT(parsed.at("hooks").at("gles_hooks_yielded") == true);
    BO_EXPECT(parsed.at("frames").at("sample_count") == 1);
    BO_EXPECT(parsed.at("frames").at("total_presents") == 2);
    BO_EXPECT(approxEqual(parsed.at("frames").at("avg_fps").get<double>(), 10.0, 0.1));
    BO_EXPECT(parsed.at("bypass").at("skipped_draw_calls") == 1234);

    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = std::filesystem::temp_directory_path() /
                      ("bo_telemetry_snap_" + std::to_string(now) + ".json");
    BO_EXPECT(bo::writeTelemetrySnapshotAtomically(path, snap, bo::kModVersion));
    BO_EXPECT(std::filesystem::exists(path));

    std::ifstream in(path);
    const auto diskJson = nlohmann::json::parse(in);
    BO_EXPECT(diskJson.at("active_backend") == "Vulkan");
    BO_EXPECT(diskJson.at("host_trigger_mode") == "manual");
    BO_EXPECT(diskJson.at("manual_blackout_requested") == true);
    BO_EXPECT(diskJson.at("hooks").at("egl_swap_hook_active") == true);
    BO_EXPECT(diskJson.at("hooks").at("gles_draw_hooks_active") == false);

    std::error_code ec;
    std::filesystem::remove(path, ec);
}

void testResetSamplesOnlyPreservesCumulativeCounters() {
    bo::FrameTelemetry telemetry;
    telemetry.setRuntimeContext("host", true, false, true, false, false, 0, true, "manual");

    int64_t t = 1'000'000'000LL;
    telemetry.recordPresent(t, bo::GraphicsBackend::Vulkan, "MCPE-Render");
    for (int i = 0; i < 10; ++i) {
        t += 100'000'000LL; // 10 FPS host blackout samples
        telemetry.recordPresent(t, bo::GraphicsBackend::Vulkan, "MCPE-Render", 90'000'000LL, false);
    }
    telemetry.recordSkippedDrawCall(500);

    const auto beforeReset = telemetry.snapshot();
    BO_EXPECT(beforeReset.sample_count == 10);
    BO_EXPECT(beforeReset.total_presents == 11);
    BO_EXPECT(beforeReset.skipped_draw_calls == 500);
    BO_EXPECT(approxEqual(beforeReset.avg_fps, 10.0, 0.1));

    // Exit blackout -> resetSamplesOnly() clears stale 10 FPS deltas without wiping totals.
    telemetry.setHostControlState(false, "manual");
    telemetry.setHeadlessState(false, 0);
    telemetry.resetSamplesOnly();

    const auto immediatelyAfter = telemetry.snapshot();
    BO_EXPECT(immediatelyAfter.sample_count == 0);
    BO_EXPECT(immediatelyAfter.avg_fps == 0.0);
    BO_EXPECT(immediatelyAfter.total_presents == 11);
    BO_EXPECT(immediatelyAfter.skipped_draw_calls == 500);
    BO_EXPECT(immediatelyAfter.active_backend == bo::GraphicsBackend::Vulkan);
    BO_EXPECT(immediatelyAfter.render_thread_name == "MCPE-Render");
    BO_EXPECT(!immediatelyAfter.manual_blackout_requested);

    // First present after reset establishes baseline (no huge gap delta!); second starts 60 FPS window.
    t += 500'000'000LL;
    telemetry.recordPresent(t, bo::GraphicsBackend::Vulkan, "MCPE-Render");
    BO_EXPECT(telemetry.snapshot().sample_count == 0);

    for (int i = 0; i < 5; ++i) {
        t += 16'666'667LL; // ~60 FPS
        telemetry.recordPresent(t, bo::GraphicsBackend::Vulkan, "MCPE-Render");
    }
    const auto afterWake = telemetry.snapshot();
    BO_EXPECT(afterWake.sample_count == 5);
    BO_EXPECT(afterWake.total_presents == 17);
    BO_EXPECT(afterWake.skipped_draw_calls == 500);
    BO_EXPECT(approxEqual(afterWake.avg_fps, 60.0, 0.2));
    BO_EXPECT(approxEqual(afterWake.one_percent_low_fps, 60.0, 0.2));
}

} // namespace

int main() {
    testZeroAndSingleSampleSafety();
    testPercentilesAndOnePercentLow();
    testRingBufferRollover();
    testJsonFormattingAndAtomicWrite();
    testResetSamplesOnlyPreservesCumulativeCounters();

    if (gFailures > 0) {
        std::cerr << "test_frame_telemetry failed with " << gFailures << " error(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "test_frame_telemetry passed\n";
    return EXIT_SUCCESS;
}
