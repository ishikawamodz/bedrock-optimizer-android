#include "bo/HeadlessPolicy.hpp"

#include <cstdlib>
#include <iostream>

namespace {

int gFailures = 0;

void expect(bool condition, const char* expr, int line) {
    if (!condition) {
        std::cerr << "FAIL [test_headless_policy.cpp:" << line << "]: " << expr << '\n';
        ++gFailures;
    }
}

#define BO_EXPECT(expr) expect((expr), #expr, __LINE__)

void testThreadEligibilityFilter() {
    // Reject Android main UI thread (tid == pid) regardless of thread name.
    BO_EXPECT(!bo::isRenderThreadEligible(1234, 1234, "main"));
    BO_EXPECT(!bo::isRenderThreadEligible(1234, 1234, "MCPE-Render"));

    // Reject Android HWUI RenderThread even when tid != pid.
    BO_EXPECT(!bo::isRenderThreadEligible(1299, 1234, "RenderThread"));

    // Accept Minecraft / RenderDragon / bgfx render worker threads.
    BO_EXPECT(bo::isRenderThreadEligible(1300, 1234, "MCPE-Render"));
    BO_EXPECT(bo::isRenderThreadEligible(1301, 1234, "bgfx - renderer"));
    BO_EXPECT(bo::isRenderThreadEligible(1302, 1234, "GLThread 42"));
    BO_EXPECT(bo::isRenderThreadEligible(1303, 1234, ""));
}

void testProfileGating() {
    bo::HostConfig host{};
    host.headless_render_bypass = true;
    host.blackout_clear = true;
    host.max_present_fps = 10;
    host.render_every_n_frames = 0;
    host.headless_delay_seconds = 0;
    host.trigger_mode = "manual";

    // Client and auto profiles MUST NEVER bypass draws even if manualBlackoutRequested is true.
    const auto clientAction = bo::decideFrameAction("client", host, 0, 60'000'000'000LL, true);
    BO_EXPECT(!clientAction.bypass_draws);
    BO_EXPECT(!clientAction.perform_blackout_clear);
    BO_EXPECT(!clientAction.is_preview_frame);
    BO_EXPECT(clientAction.target_present_fps == 0);
    BO_EXPECT(!clientAction.delay_active);
    BO_EXPECT(clientAction.delay_remaining_seconds == 0);

    const auto autoAction =
        bo::decideFrameAction(bo::resolveEffectiveProfile("auto"), host, 1, 60'000'000'000LL, true);
    BO_EXPECT(!autoAction.bypass_draws);
    BO_EXPECT(!autoAction.perform_blackout_clear);
    BO_EXPECT(autoAction.target_present_fps == 0);
    BO_EXPECT(!autoAction.delay_active);
    BO_EXPECT(autoAction.delay_remaining_seconds == 0);

    // Host profile with headless_render_bypass disabled does not bypass draws or count down.
    bo::HostConfig disabledHost = host;
    disabledHost.headless_render_bypass = false;
    disabledHost.trigger_mode = "delay";
    disabledHost.headless_delay_seconds = 30;
    const auto disabledAction = bo::decideFrameAction("host", disabledHost, 0, 0, true);
    BO_EXPECT(!disabledAction.bypass_draws);
    BO_EXPECT(!disabledAction.perform_blackout_clear);
    BO_EXPECT(disabledAction.target_present_fps == 0);
    BO_EXPECT(!disabledAction.delay_active);
    BO_EXPECT(disabledAction.delay_remaining_seconds == 0);
}

void testHostManualTriggerMode() {
    bo::HostConfig host{};
    host.headless_render_bypass = true;
    host.blackout_clear = true;
    host.max_present_fps = 10;
    host.render_every_n_frames = 0;
    host.headless_delay_seconds = 30;
    host.trigger_mode = "manual";

    // Manual mode OFF: stays 100% visible regardless of elapsed time (even after 600s).
    const auto offAtBoot = bo::decideFrameAction("host", host, 0, -1, false);
    BO_EXPECT(!offAtBoot.bypass_draws);
    BO_EXPECT(!offAtBoot.perform_blackout_clear);
    BO_EXPECT(!offAtBoot.is_preview_frame);
    BO_EXPECT(offAtBoot.target_present_fps == 0);
    BO_EXPECT(!offAtBoot.delay_active);
    BO_EXPECT(offAtBoot.delay_remaining_seconds == 0);

    const auto offLater = bo::decideFrameAction("host", host, 5000, 600'000'000'000LL, false);
    BO_EXPECT(!offLater.bypass_draws);
    BO_EXPECT(!offLater.perform_blackout_clear);
    BO_EXPECT(offLater.target_present_fps == 0);
    BO_EXPECT(!offLater.delay_active);

    // Manual mode ON (render_every_n_frames == 0): engages pure #000000 blackout immediately.
    const auto onPure = bo::decideFrameAction("host", host, 10, 1'000'000'000LL, true);
    BO_EXPECT(onPure.bypass_draws);
    BO_EXPECT(onPure.perform_blackout_clear);
    BO_EXPECT(!onPure.is_preview_frame);
    BO_EXPECT(onPure.target_present_fps == 10);
    BO_EXPECT(!onPure.delay_active);
    BO_EXPECT(onPure.delay_remaining_seconds == 0);

    // Manual mode ON (render_every_n_frames > 0): zero-strobe preview policy preserved.
    host.render_every_n_frames = 10;
    const auto onPreview = bo::decideFrameAction("host", host, 20, 1'000'000'000LL, true);
    BO_EXPECT(!onPreview.bypass_draws);
    BO_EXPECT(!onPreview.perform_blackout_clear);
    BO_EXPECT(onPreview.is_preview_frame);
    BO_EXPECT(onPreview.target_present_fps == 10);

    const auto onSkip = bo::decideFrameAction("host", host, 21, 1'000'000'000LL, true);
    BO_EXPECT(onSkip.bypass_draws);
    BO_EXPECT(!onSkip.perform_blackout_clear);
    BO_EXPECT(!onSkip.is_preview_frame);
    BO_EXPECT(onSkip.target_present_fps == 10);
}

void testHostStartupMenuDelayAndManualOverride() {
    constexpr int64_t kSec = 1'000'000'000LL;
    bo::HostConfig host{};
    host.headless_render_bypass = true;
    host.blackout_clear = true;
    host.max_present_fps = 10;
    host.render_every_n_frames = 0;
    host.headless_delay_seconds = 30;
    host.trigger_mode = "delay";

    // Frame 0 before first present (elapsed == -1): menu renders normally, full 30s remaining.
    const auto prePresent = bo::decideFrameAction("host", host, 0, -1, false);
    BO_EXPECT(!prePresent.bypass_draws);
    BO_EXPECT(!prePresent.perform_blackout_clear);
    BO_EXPECT(!prePresent.is_preview_frame);
    BO_EXPECT(prePresent.target_present_fps == 0);
    BO_EXPECT(prePresent.delay_active);
    BO_EXPECT(prePresent.delay_remaining_seconds == 30);

    // At 0s, 15s, and 29.9s: delay remains active, draws & blackout stay off, uncapped menu FPS.
    const auto at0s = bo::decideFrameAction("host", host, 1, 0, false);
    BO_EXPECT(!at0s.bypass_draws);
    BO_EXPECT(!at0s.perform_blackout_clear);
    BO_EXPECT(at0s.target_present_fps == 0);
    BO_EXPECT(at0s.delay_active);
    BO_EXPECT(at0s.delay_remaining_seconds == 30);

    const auto at15s = bo::decideFrameAction("host", host, 100, 15 * kSec, false);
    BO_EXPECT(!at15s.bypass_draws);
    BO_EXPECT(!at15s.perform_blackout_clear);
    BO_EXPECT(at15s.target_present_fps == 0);
    BO_EXPECT(at15s.delay_active);
    BO_EXPECT(at15s.delay_remaining_seconds == 15);

    // Early manual override during countdown engages blackout immediately.
    const auto earlyManual = bo::decideFrameAction("host", host, 101, 15 * kSec, true);
    BO_EXPECT(earlyManual.bypass_draws);
    BO_EXPECT(earlyManual.perform_blackout_clear);
    BO_EXPECT(earlyManual.target_present_fps == 10);
    BO_EXPECT(!earlyManual.delay_active);
    BO_EXPECT(earlyManual.delay_remaining_seconds == 0);

    const auto at29_9s = bo::decideFrameAction("host", host, 250, 29 * kSec + 900'000'000LL, false);
    BO_EXPECT(!at29_9s.bypass_draws);
    BO_EXPECT(!at29_9s.perform_blackout_clear);
    BO_EXPECT(at29_9s.target_present_fps == 0);
    BO_EXPECT(at29_9s.delay_active);
    BO_EXPECT(at29_9s.delay_remaining_seconds == 1);

    // At exactly 30.0s: pure blackout mode engages automatically.
    const auto at30s = bo::decideFrameAction("host", host, 251, 30 * kSec, false);
    BO_EXPECT(at30s.bypass_draws);
    BO_EXPECT(at30s.perform_blackout_clear);
    BO_EXPECT(!at30s.is_preview_frame);
    BO_EXPECT(at30s.target_present_fps == 10);
    BO_EXPECT(!at30s.delay_active);
    BO_EXPECT(at30s.delay_remaining_seconds == 0);
}

void testHostPureBlackoutAndZeroDelayImmediate() {
    bo::HostConfig host{};
    host.headless_render_bypass = true;
    host.blackout_clear = true;
    host.max_present_fps = 10;
    host.render_every_n_frames = 0;
    host.headless_delay_seconds = 0;
    host.trigger_mode = "delay";

    // With delay mode and headless_delay_seconds == 0, pure blackout engages immediately.
    for (uint64_t i = 0; i < 60; ++i) {
        const auto action = bo::decideFrameAction("host", host, i, -1, false);
        BO_EXPECT(action.bypass_draws);
        BO_EXPECT(action.perform_blackout_clear);
        BO_EXPECT(!action.is_preview_frame);
        BO_EXPECT(action.target_present_fps == 10);
        BO_EXPECT(!action.delay_active);
        BO_EXPECT(action.delay_remaining_seconds == 0);
    }

    // With blackout_clear == false, draws are bypassed without color clears.
    host.blackout_clear = false;
    const auto noClear = bo::decideFrameAction("host", host, 5, 0, false);
    BO_EXPECT(noClear.bypass_draws);
    BO_EXPECT(!noClear.perform_blackout_clear);
    BO_EXPECT(!noClear.is_preview_frame);
    BO_EXPECT(noClear.target_present_fps == 10);
    BO_EXPECT(!noClear.delay_active);
    BO_EXPECT(noClear.delay_remaining_seconds == 0);
}

void testHostZeroStrobePreviewFrames() {
    constexpr int64_t kAfterDelayNs = 35'000'000'000LL;
    bo::HostConfig host{};
    host.headless_render_bypass = true;
    host.blackout_clear = true;
    host.max_present_fps = 15;
    host.headless_delay_seconds = 30;
    host.trigger_mode = "delay";

    // Case 1: render_every_n_frames == 1 (live paced rendering; zero blackout clears).
    host.render_every_n_frames = 1;
    for (uint64_t i = 0; i < 30; ++i) {
        const auto action = bo::decideFrameAction("host", host, i, kAfterDelayNs, false);
        BO_EXPECT(!action.bypass_draws);
        BO_EXPECT(!action.perform_blackout_clear);
        BO_EXPECT(action.is_preview_frame);
        BO_EXPECT(action.target_present_fps == 15);
        BO_EXPECT(!action.delay_active);
        BO_EXPECT(action.delay_remaining_seconds == 0);
    }

    // Case 2: render_every_n_frames == 15 (periodic preview; NEVER clears black to prevent strobe).
    host.render_every_n_frames = 15;
    for (uint64_t i = 0; i <= 60; ++i) {
        const auto action = bo::decideFrameAction("host", host, i, kAfterDelayNs, false);
        BO_EXPECT(action.target_present_fps == 15);
        BO_EXPECT(!action.perform_blackout_clear); // Zero-strobe invariant!
        BO_EXPECT(!action.delay_active);
        BO_EXPECT(action.delay_remaining_seconds == 0);
        if (i % 15 == 0) {
            BO_EXPECT(!action.bypass_draws);
            BO_EXPECT(action.is_preview_frame);
        } else {
            BO_EXPECT(action.bypass_draws);
            BO_EXPECT(!action.is_preview_frame);
        }
    }

    // Out-of-bounds host.max_present_fps is defensively clamped to [4, 30].
    host.max_present_fps = 1;
    BO_EXPECT(bo::decideFrameAction("host", host, 1, kAfterDelayNs, false).target_present_fps == 4);
    host.max_present_fps = 90;
    BO_EXPECT(bo::decideFrameAction("host", host, 1, kAfterDelayNs, false).target_present_fps == 30);
}

} // namespace

int main() {
    testThreadEligibilityFilter();
    testProfileGating();
    testHostManualTriggerMode();
    testHostStartupMenuDelayAndManualOverride();
    testHostPureBlackoutAndZeroDelayImmediate();
    testHostZeroStrobePreviewFrames();

    if (gFailures > 0) {
        std::cerr << "test_headless_policy failed with " << gFailures << " error(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "test_headless_policy passed\n";
    return EXIT_SUCCESS;
}
