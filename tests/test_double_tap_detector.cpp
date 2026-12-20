#include "bo/DoubleTapDetector.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace {

int gFailures = 0;

void expect(bool condition, const char* expr, int line) {
    if (!condition) {
        std::cerr << "FAIL [test_double_tap_detector.cpp:" << line << "]: " << expr << '\n';
        ++gFailures;
    }
}

#define BO_EXPECT(expr) expect((expr), #expr, __LINE__)

void testValidDoubleTapAndTripleTapNoDoubleFire() {
    bo::DoubleTapDetector detector;

    // First tap does not trigger.
    BO_EXPECT(!detector.onTouchDown(0, 500.0f, 300.0f, 1000, 400));
    // Second tap within window (350 ms <= 400 ms) and within radius (~50 px <= 120 px) triggers.
    BO_EXPECT(detector.onTouchDown(0, 530.0f, 340.0f, 1350, 400));
    // Immediate third tap starts a fresh sequence and MUST NOT double-fire.
    BO_EXPECT(!detector.onTouchDown(0, 530.0f, 340.0f, 1450, 400));
    // Fourth tap completes the second distinct double-tap.
    BO_EXPECT(detector.onTouchDown(0, 535.0f, 342.0f, 1600, 400));

    // Exact boundary (delta == windowMs, distance == maxDistancePx) succeeds.
    BO_EXPECT(!detector.onTouchDown(0, 100.0f, 100.0f, 5000, 400, 120.0f));
    BO_EXPECT(detector.onTouchDown(0, 220.0f, 100.0f, 5400, 400, 120.0f));
}

void testExpiredWindowAndExcessiveDistance() {
    bo::DoubleTapDetector detector;

    // Expired window (401 ms > 400 ms) does not fire, but becomes new pending tap.
    BO_EXPECT(!detector.onTouchDown(0, 400.0f, 400.0f, 1000, 400));
    BO_EXPECT(!detector.onTouchDown(0, 405.0f, 405.0f, 1401, 400));
    // Follow-up tap within 400 ms of the second tap fires cleanly.
    BO_EXPECT(detector.onTouchDown(0, 410.0f, 408.0f, 1700, 400));

    // Excessive distance (> 120 px) does not fire, becomes new pending tap.
    BO_EXPECT(!detector.onTouchDown(0, 100.0f, 100.0f, 3000, 400, 120.0f));
    BO_EXPECT(!detector.onTouchDown(0, 221.0f, 100.0f, 3150, 400, 120.0f));
    BO_EXPECT(detector.onTouchDown(0, 225.0f, 105.0f, 3300, 400, 120.0f));
}

void testPointerMismatchBackwardTimestampAndReset() {
    bo::DoubleTapDetector detector;

    // Different pointer IDs must not trigger double-tap.
    BO_EXPECT(!detector.onTouchDown(0, 300.0f, 300.0f, 1000, 400));
    BO_EXPECT(!detector.onTouchDown(1, 300.0f, 300.0f, 1100, 400));
    BO_EXPECT(!detector.onTouchDown(0, 300.0f, 300.0f, 1200, 400));
    // Same pointer ID twice in a row triggers.
    BO_EXPECT(detector.onTouchDown(0, 302.0f, 302.0f, 1300, 400));

    // Backward timestamp clears pending state without firing.
    BO_EXPECT(!detector.onTouchDown(0, 300.0f, 300.0f, 2000, 400));
    BO_EXPECT(!detector.onTouchDown(0, 300.0f, 300.0f, 1900, 400));
    BO_EXPECT(!detector.onTouchDown(0, 300.0f, 300.0f, 2050, 400));

    // Invalid inputs (negative timestamp, invalid window, NaN coordinates) reset cleanly.
    BO_EXPECT(!detector.onTouchDown(0, 300.0f, 300.0f, -10, 400));
    BO_EXPECT(!detector.onTouchDown(0, 300.0f, 300.0f, 5000, 0));
    BO_EXPECT(!detector.onTouchDown(0, std::numeric_limits<float>::quiet_NaN(), 300.0f, 5100, 400));

    // Explicit reset cancels a pending tap.
    BO_EXPECT(!detector.onTouchDown(0, 300.0f, 300.0f, 6000, 400));
    detector.reset();
    BO_EXPECT(!detector.onTouchDown(0, 300.0f, 300.0f, 6100, 400));
    BO_EXPECT(detector.onTouchDown(0, 300.0f, 300.0f, 6200, 400));
}

} // namespace

int main() {
    testValidDoubleTapAndTripleTapNoDoubleFire();
    testExpiredWindowAndExcessiveDistance();
    testPointerMismatchBackwardTimestampAndReset();

    if (gFailures > 0) {
        std::cerr << "test_double_tap_detector failed with " << gFailures << " error(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "test_double_tap_detector passed\n";
    return EXIT_SUCCESS;
}
