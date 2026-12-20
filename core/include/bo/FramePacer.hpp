#pragma once

#include <cstdint>

namespace bo {

inline constexpr int64_t kMaxSingleWaitNs = 250'000'000LL;         // 250 ms ANR safety ceiling
inline constexpr int64_t kDefaultSpinLeadNs = 1'500'000LL;         // 1.5 ms sub-ms spin window
inline constexpr int64_t kInterruptibleSleepSliceNs = 20'000'000LL; // 20 ms max sleep slice

struct WaitPlan {
    int64_t sleep_ns = 0;
    int64_t spin_until_ns = 0;
    bool clamped_reset = false;

    bool operator==(const WaitPlan&) const = default;
};

class FramePacer {
  public:
    FramePacer() = default;

    void reset() noexcept;

    [[nodiscard]] WaitPlan computeWaitPlan(int64_t nowNs,
                                           int targetFps,
                                           bool preciseSpin) noexcept;

  private:
    int64_t mNextDeadlineNs = 0;
    int mLastTargetFps = 0;
    bool mHasDeadline = false;
};

} // namespace bo
