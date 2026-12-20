#include "bo/FramePacer.hpp"

#include <cstdlib>
#include <iostream>

namespace {

int gFailures = 0;

void expect(bool condition, const char* expr, int line) {
    if (!condition) {
        std::cerr << "FAIL [test_frame_pacer.cpp:" << line << "]: " << expr << '\n';
        ++gFailures;
    }
}

#define BO_EXPECT(expr) expect((expr), #expr, __LINE__)

void testUncappedZeroTarget() {
    bo::FramePacer pacer;
    const auto p0 = pacer.computeWaitPlan(1'000'000'000LL, 0, true);
    BO_EXPECT(p0.sleep_ns == 0);
    BO_EXPECT(p0.spin_until_ns == 0);
    BO_EXPECT(!p0.clamped_reset);

    const auto pNeg = pacer.computeWaitPlan(1'010'000'000LL, -60, true);
    BO_EXPECT(pNeg.sleep_ns == 0);
    BO_EXPECT(pNeg.spin_until_ns == 0);
    BO_EXPECT(!pNeg.clamped_reset);
}

void testClient60FpsWithAndWithoutSpin() {
    constexpr int64_t kInterval60Ns = 1'000'000'000LL / 60LL; // 16,666,666 ns

    // With precise spin enabled
    {
        bo::FramePacer pacer;
        int64_t t = 1'000'000'000LL;
        const auto p0 = pacer.computeWaitPlan(t, 60, true);
        BO_EXPECT(p0.clamped_reset);
        BO_EXPECT(p0.sleep_ns == 0);
        BO_EXPECT(p0.spin_until_ns == 0);

        // Next frame finishes 5 ms later -> should target t + kInterval60Ns
        const int64_t t1 = t + 5'000'000LL;
        const auto p1 = pacer.computeWaitPlan(t1, 60, true);
        BO_EXPECT(!p1.clamped_reset);
        BO_EXPECT(p1.spin_until_ns == t + kInterval60Ns);
        BO_EXPECT(p1.sleep_ns == (kInterval60Ns - 5'000'000LL) - bo::kDefaultSpinLeadNs);

        // Frame arriving within spin lead window (< 1.5 ms remaining) -> spin only
        const int64_t t2 = t + (2 * kInterval60Ns) - 800'000LL;
        const auto p2 = pacer.computeWaitPlan(t2, 60, true);
        BO_EXPECT(!p2.clamped_reset);
        BO_EXPECT(p2.sleep_ns == 0);
        BO_EXPECT(p2.spin_until_ns == t + (2 * kInterval60Ns));
    }

    // With precise spin disabled (coarse sleep only)
    {
        bo::FramePacer pacer;
        const int64_t t = 2'000'000'000LL;
        (void)pacer.computeWaitPlan(t, 60, false);

        const int64_t t1 = t + 4'000'000LL;
        const auto p1 = pacer.computeWaitPlan(t1, 60, false);
        BO_EXPECT(!p1.clamped_reset);
        BO_EXPECT(p1.spin_until_ns == 0);
        BO_EXPECT(p1.sleep_ns == kInterval60Ns - 4'000'000LL);
    }
}

void testHost10FpsPacing() {
    bo::FramePacer pacer;
    constexpr int64_t kInterval10Ns = 100'000'000LL; // 100 ms

    const int64_t t0 = 5'000'000'000LL;
    const auto p0 = pacer.computeWaitPlan(t0, 10, false);
    BO_EXPECT(p0.clamped_reset);
    BO_EXPECT(p0.sleep_ns == 0);

    // Frame finishes 2 ms later (draws bypassed) -> sleeps 98 ms
    const auto p1 = pacer.computeWaitPlan(t0 + 2'000'000LL, 10, false);
    BO_EXPECT(!p1.clamped_reset);
    BO_EXPECT(p1.sleep_ns == 98'000'000LL);
    BO_EXPECT(p1.spin_until_ns == 0);

    // Next frame finishes at t0 + 102 ms -> sleeps 98 ms (drift-free 100 ms cadence)
    const auto p2 = pacer.computeWaitPlan(t0 + kInterval10Ns + 2'000'000LL, 10, false);
    BO_EXPECT(!p2.clamped_reset);
    BO_EXPECT(p2.sleep_ns == 98'000'000LL);
}

void testStallResetPreventsCatchUpBurst() {
    bo::FramePacer pacer;
    constexpr int64_t kInterval60Ns = 1'000'000'000LL / 60LL;

    const int64_t t0 = 10'000'000'000LL;
    (void)pacer.computeWaitPlan(t0, 60, false);

    // Stall for 200 ms (> 2 * 16.67 ms) -> must reset deadline cleanly with no burst
    const int64_t tStall = t0 + 200'000'000LL;
    const auto pStall = pacer.computeWaitPlan(tStall, 60, false);
    BO_EXPECT(pStall.clamped_reset);
    BO_EXPECT(pStall.sleep_ns == 0);
    BO_EXPECT(pStall.spin_until_ns == 0);

    // Next fast frame 3 ms after stall MUST wait ~13.67 ms (not burst uncapped!)
    const auto pAfter = pacer.computeWaitPlan(tStall + 3'000'000LL, 60, false);
    BO_EXPECT(!pAfter.clamped_reset);
    BO_EXPECT(pAfter.sleep_ns == kInterval60Ns - 3'000'000LL);
}

void testStrict250MsMaxWaitCapInvariant() {
    bo::FramePacer pacer;
    const int64_t t0 = 20'000'000'000LL;

    // Even if called with pathological targetFps = 1 (1000 ms interval), single wait <= 250 ms.
    const auto p0 = pacer.computeWaitPlan(t0, 1, false);
    BO_EXPECT(p0.clamped_reset);

    const auto p1 = pacer.computeWaitPlan(t0 + 1'000'000LL, 1, false);
    BO_EXPECT(p1.sleep_ns <= bo::kMaxSingleWaitNs);
    BO_EXPECT(p1.sleep_ns == bo::kMaxSingleWaitNs - 1'000'000LL);

    // Also test with preciseSpin = true at targetFps = 2 (500 ms interval).
    bo::FramePacer spinPacer;
    (void)spinPacer.computeWaitPlan(t0, 2, true);
    const auto pSpin = spinPacer.computeWaitPlan(t0 + 1'000'000LL, 2, true);
    const int64_t totalWait = pSpin.spin_until_ns - (t0 + 1'000'000LL);
    BO_EXPECT(totalWait <= bo::kMaxSingleWaitNs);
    BO_EXPECT(pSpin.sleep_ns <= bo::kMaxSingleWaitNs);
}

} // namespace

int main() {
    testUncappedZeroTarget();
    testClient60FpsWithAndWithoutSpin();
    testHost10FpsPacing();
    testStallResetPreventsCatchUpBurst();
    testStrict250MsMaxWaitCapInvariant();

    if (gFailures > 0) {
        std::cerr << "test_frame_pacer failed with " << gFailures << " error(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "test_frame_pacer passed\n";
    return EXIT_SUCCESS;
}
