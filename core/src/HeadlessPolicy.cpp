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
                              uint64_t presentIndex) noexcept {
    if (effectiveProfile != "host" || !host.headless_render_bypass) {
        return FrameAction{
            .bypass_draws = false,
            .perform_blackout_clear = false,
            .is_preview_frame = false,
            .target_present_fps = 0,
        };
    }

    const int clampedPresentFps =
        std::clamp(host.max_present_fps, kMinHostMaxPresentFps, kMaxHostMaxPresentFps);
    const int clampedEveryN =
        std::clamp(host.render_every_n_frames, kMinHostRenderEveryN, kMaxHostRenderEveryN);

    if (clampedEveryN > 0 && (presentIndex % static_cast<uint64_t>(clampedEveryN)) == 0) {
        return FrameAction{
            .bypass_draws = false,
            .perform_blackout_clear = false,
            .is_preview_frame = true,
            .target_present_fps = clampedPresentFps,
        };
    }

    return FrameAction{
        .bypass_draws = true,
        .perform_blackout_clear = host.blackout_clear,
        .is_preview_frame = false,
        .target_present_fps = clampedPresentFps,
    };
}

} // namespace bo
