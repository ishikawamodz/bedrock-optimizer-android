#include "bo/FramePacer.hpp"

#include <algorithm>

namespace bo {

namespace {

inline constexpr int64_t kNanosecondsPerSecond = 1'000'000'000LL;

} // namespace

void FramePacer::reset() noexcept {
    mNextDeadlineNs = 0;
    mLastTargetFps = 0;
    mHasDeadline = false;
}

WaitPlan FramePacer::computeWaitPlan(int64_t nowNs, int targetFps, bool preciseSpin) noexcept {
    if (targetFps <= 0) {
        reset();
        return WaitPlan{};
    }

    const int64_t rawIntervalNs = kNanosecondsPerSecond / static_cast<int64_t>(targetFps);
    const int64_t frameIntervalNs = std::clamp(rawIntervalNs, int64_t{1}, kMaxSingleWaitNs);

    // First frame, FPS target change, or monotonic clock regression: establish clean cadence.
    if (!mHasDeadline || mLastTargetFps != targetFps ||
        nowNs < (mNextDeadlineNs - frameIntervalNs)) {
        mNextDeadlineNs = nowNs + frameIntervalNs;
        mLastTargetFps = targetFps;
        mHasDeadline = true;
        return WaitPlan{
            .sleep_ns = 0,
            .spin_until_ns = 0,
            .clamped_reset = true,
        };
    }

    // Frame arrived on or after the deadline.
    if (nowNs >= mNextDeadlineNs) {
        const int64_t overrunNs = nowNs - mNextDeadlineNs;
        // Reset cleanly if frame stalled by > 2 * frame_interval (no catch-up burst).
        if (overrunNs > (2 * frameIntervalNs)) {
            mNextDeadlineNs = nowNs + frameIntervalNs;
            return WaitPlan{
                .sleep_ns = 0,
                .spin_until_ns = 0,
                .clamped_reset = true,
            };
        }

        // Minor overrun: advance phase; if still behind nowNs, re-anchor to prevent burst.
        mNextDeadlineNs += frameIntervalNs;
        if (mNextDeadlineNs <= nowNs) {
            mNextDeadlineNs = nowNs + frameIntervalNs;
            return WaitPlan{
                .sleep_ns = 0,
                .spin_until_ns = 0,
                .clamped_reset = true,
            };
        }

        return WaitPlan{
            .sleep_ns = 0,
            .spin_until_ns = 0,
            .clamped_reset = false,
        };
    }

    // Frame arrived early: compute wait up to deadline, strictly capped at kMaxSingleWaitNs.
    const int64_t rawRemainingNs = mNextDeadlineNs - nowNs;
    const int64_t waitNs = std::min(rawRemainingNs, kMaxSingleWaitNs);
    const int64_t targetWakeNs = nowNs + waitNs;

    // Advance deadline drift-free from the scheduled wake point.
    mNextDeadlineNs = targetWakeNs + frameIntervalNs;

    WaitPlan plan{};
    plan.clamped_reset = (rawRemainingNs > kMaxSingleWaitNs);
    if (!preciseSpin) {
        plan.sleep_ns = waitNs;
        plan.spin_until_ns = 0;
    } else {
        plan.spin_until_ns = targetWakeNs;
        if (waitNs > kDefaultSpinLeadNs) {
            plan.sleep_ns = waitNs - kDefaultSpinLeadNs;
        } else {
            plan.sleep_ns = 0;
        }
    }

    return plan;
}

} // namespace bo
