#pragma once

#include <cstdint>

namespace bo {

// Deterministic, zero-allocation primary-touch double-tap detector used to exit
// Host AMOLED blackout cleanly without consuming gameplay input when idle.
class DoubleTapDetector {
  public:
    static constexpr float kDefaultMaxDistancePx = 120.0f;

    [[nodiscard]] bool onTouchDown(int pointerId,
                                   float x,
                                   float y,
                                   int64_t nowMs,
                                   int windowMs,
                                   float maxDistancePx = kDefaultMaxDistancePx) noexcept;

    void reset() noexcept;

  private:
    bool mHasPendingTap = false;
    int mPendingPointerId = -1;
    float mPendingX = 0.0f;
    float mPendingY = 0.0f;
    int64_t mPendingTimeMs = 0;
};

} // namespace bo
