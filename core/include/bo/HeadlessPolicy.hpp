#pragma once

#include <cstdint>
#include <string_view>

#include "bo/Config.hpp"

namespace bo {

struct FrameAction {
    bool bypass_draws = false;
    bool perform_blackout_clear = false;
    bool is_preview_frame = false;
    int target_present_fps = 0;
    bool delay_active = false;
    int delay_remaining_seconds = 0;

    bool operator==(const FrameAction&) const = default;
};

// Rejects Android main UI thread (tid == pid) and Android HWUI ("RenderThread").
[[nodiscard]] bool isRenderThreadEligible(int tid,
                                          int pid,
                                          std::string_view threadName) noexcept;

[[nodiscard]] FrameAction decideFrameAction(std::string_view effectiveProfile,
                                            const HostConfig& host,
                                            uint64_t presentIndex,
                                            int64_t elapsedSinceFirstPresentNs = -1,
                                            bool manualBlackoutRequested = false) noexcept;

} // namespace bo
