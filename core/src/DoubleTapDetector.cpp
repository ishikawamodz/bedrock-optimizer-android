#include "bo/DoubleTapDetector.hpp"

#include <cmath>

namespace bo {

bool DoubleTapDetector::onTouchDown(int pointerId,
                                    float x,
                                    float y,
                                    int64_t nowMs,
                                    int windowMs,
                                    float maxDistancePx) noexcept {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(maxDistancePx) ||
        maxDistancePx < 0.0f || nowMs < 0 || windowMs <= 0) {
        reset();
        return false;
    }

    if (mHasPendingTap) {
        const int64_t deltaMs = nowMs - mPendingTimeMs;
        if (deltaMs < 0) {
            // Backward/non-monotonic timestamp: reject and clear pending tap.
            reset();
            return false;
        }

        const float dx = x - mPendingX;
        const float dy = y - mPendingY;
        const float distSq = dx * dx + dy * dy;
        const float maxDistSq = maxDistancePx * maxDistancePx;

        if (pointerId == mPendingPointerId && deltaMs <= static_cast<int64_t>(windowMs) &&
            distSq <= maxDistSq) {
            // Confirmed double-tap: clear pending tap so a triple-tap never double-fires.
            reset();
            return true;
        }
    }

    mHasPendingTap = true;
    mPendingPointerId = pointerId;
    mPendingX = x;
    mPendingY = y;
    mPendingTimeMs = nowMs;
    return false;
}

void DoubleTapDetector::reset() noexcept {
    mHasPendingTap = false;
    mPendingPointerId = -1;
    mPendingX = 0.0f;
    mPendingY = 0.0f;
    mPendingTimeMs = 0;
}

} // namespace bo
