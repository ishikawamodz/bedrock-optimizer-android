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

    // Client and auto profiles MUST NEVER bypass draws.
    const auto clientAction = bo::decideFrameAction("client", host, 0);
    BO_EXPECT(!clientAction.bypass_draws);
    BO_EXPECT(!clientAction.perform_blackout_clear);
    BO_EXPECT(!clientAction.is_preview_frame);
    BO_EXPECT(clientAction.target_present_fps == 0);

    const auto autoAction = bo::decideFrameAction(bo::resolveEffectiveProfile("auto"), host, 1);
    BO_EXPECT(!autoAction.bypass_draws);
    BO_EXPECT(!autoAction.perform_blackout_clear);
    BO_EXPECT(autoAction.target_present_fps == 0);

    // Host profile with headless_render_bypass disabled does not bypass draws.
    bo::HostConfig disabledHost = host;
    disabledHost.headless_render_bypass = false;
    const auto disabledAction = bo::decideFrameAction("host", disabledHost, 0);
    BO_EXPECT(!disabledAction.bypass_draws);
    BO_EXPECT(!disabledAction.perform_blackout_clear);
    BO_EXPECT(disabledAction.target_present_fps == 0);
}

void testHostPureBlackoutAndNoClear() {
    bo::HostConfig host{};
    host.headless_render_bypass = true;
    host.blackout_clear = true;
    host.max_present_fps = 10;
    host.render_every_n_frames = 0;

    for (uint64_t i = 0; i < 60; ++i) {
        const auto action = bo::decideFrameAction("host", host, i);
        BO_EXPECT(action.bypass_draws);
        BO_EXPECT(action.perform_blackout_clear);
        BO_EXPECT(!action.is_preview_frame);
        BO_EXPECT(action.target_present_fps == 10);
    }

    // With blackout_clear == false, draws are bypassed without color clears.
    host.blackout_clear = false;
    const auto noClear = bo::decideFrameAction("host", host, 5);
    BO_EXPECT(noClear.bypass_draws);
    BO_EXPECT(!noClear.perform_blackout_clear);
    BO_EXPECT(!noClear.is_preview_frame);
    BO_EXPECT(noClear.target_present_fps == 10);
}

void testHostPeriodicScrcpyPreviewFrames() {
    bo::HostConfig host{};
    host.headless_render_bypass = true;
    host.blackout_clear = true;
    host.max_present_fps = 12;
    host.render_every_n_frames = 30;

    for (uint64_t i = 0; i <= 90; ++i) {
        const auto action = bo::decideFrameAction("host", host, i);
        BO_EXPECT(action.target_present_fps == 12);
        if (i % 30 == 0) {
            BO_EXPECT(!action.bypass_draws);
            BO_EXPECT(!action.perform_blackout_clear);
            BO_EXPECT(action.is_preview_frame);
        } else {
            BO_EXPECT(action.bypass_draws);
            BO_EXPECT(action.perform_blackout_clear);
            BO_EXPECT(!action.is_preview_frame);
        }
    }

    // Out-of-bounds host.max_present_fps is defensively clamped to [4, 30].
    host.max_present_fps = 1;
    BO_EXPECT(bo::decideFrameAction("host", host, 1).target_present_fps == 4);
    host.max_present_fps = 90;
    BO_EXPECT(bo::decideFrameAction("host", host, 1).target_present_fps == 30);
}

} // namespace

int main() {
    testThreadEligibilityFilter();
    testProfileGating();
    testHostPureBlackoutAndNoClear();
    testHostPeriodicScrcpyPreviewFrames();

    if (gFailures > 0) {
        std::cerr << "test_headless_policy failed with " << gFailures << " error(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "test_headless_policy passed\n";
    return EXIT_SUCCESS;
}
