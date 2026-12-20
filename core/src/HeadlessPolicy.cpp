#include "bo/HeadlessPolicy.hpp"

#include <algorithm>

namespace bo {

bool isRenderThreadEligible(int tid, int pid, std::string_view threadName) noexcept {
    if (tid == pid) {
        return false;
    }
    if (threadName == "RenderThread") {
        return false;
    }
    return true;
}

FrameAction decideFrameAction(std::string_view effectiveProfile,
                              const HostConfig& host,
                              uint64_t presentIndex,
                              int64_t elapsedSinceFirstPresentNs,
                              bool manualBlackoutRequested) noexcept {
    if (effectiveProfile != "host" || !host.headless_render_bypass) {
        return FrameAction{
            .bypass_draws = false,
            .perform_blackout_clear = false,
            .is_preview_frame = false,
            .target_present_fps = 0,
            .delay_active = false,
            .delay_remaining_seconds = 0,
        };
    }

    const bool isDelayMode = (host.trigger_mode == "delay");
    if (!isDelayMode) {
        // Manual trigger mode (default): keep menus and world 100% visible until explicitly
        // requested via the AMOLED Blackout floating button / ModMenu toggle.
        if (!manualBlackoutRequested) {
            return FrameAction{
                .bypass_draws = false,
                .perform_blackout_clear = false,
                .is_preview_frame = false,
                .target_present_fps = 0,
                .delay_active = false,
                .delay_remaining_seconds = 0,
            };
        }
    } else if (!manualBlackoutRequested) {
        // Delay trigger mode: wait for headless_delay_seconds unless manually engaged early.
        const int delaySeconds =
            std::clamp(host.headless_delay_seconds, kMinHostHeadlessDelaySeconds,
                       kMaxHostHeadlessDelaySeconds);
        constexpr int64_t kNsPerSecond = 1'000'000'000LL;
        const int64_t delayNs = static_cast<int64_t>(delaySeconds) * kNsPerSecond;

        if (delaySeconds > 0 &&
            (elapsedSinceFirstPresentNs < 0 || elapsedSinceFirstPresentNs < delayNs)) {
            int remainingSeconds = delaySeconds;
            if (elapsedSinceFirstPresentNs >= 0) {
                const int64_t remainingNs = delayNs - elapsedSinceFirstPresentNs;
                remainingSeconds =
                    static_cast<int>((remainingNs + kNsPerSecond - 1) / kNsPerSecond);
            }
            return FrameAction{
                .bypass_draws = false,
                .perform_blackout_clear = false,
                .is_preview_frame = false,
                .target_present_fps = 0,
                .delay_active = true,
                .delay_remaining_seconds = remainingSeconds,
            };
        }
    }

    const int clampedPresentFps =
        std::clamp(host.max_present_fps, kMinHostMaxPresentFps, kMaxHostMaxPresentFps);
    const int clampedEveryN =
        std::clamp(host.render_every_n_frames, kMinHostRenderEveryN, kMaxHostRenderEveryN);

    if (clampedEveryN == 0) {
        // Pure blackout mode: skip all draws and optionally clear to #000000.
        return FrameAction{
            .bypass_draws = true,
            .perform_blackout_clear = host.blackout_clear,
            .is_preview_frame = false,
            .target_present_fps = clampedPresentFps,
            .delay_active = false,
            .delay_remaining_seconds = 0,
        };
    }

    // Zero-strobe preview mode (clampedEveryN > 0): never perform #000000 blackout clears
    // between live preview frames.
    const bool isPreview = (presentIndex % static_cast<uint64_t>(clampedEveryN)) == 0;
    return FrameAction{
        .bypass_draws = !isPreview,
        .perform_blackout_clear = false,
        .is_preview_frame = isPreview,
        .target_present_fps = clampedPresentFps,
        .delay_active = false,
        .delay_remaining_seconds = 0,
    };
}

} // namespace bo
