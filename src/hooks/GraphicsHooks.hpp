#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "bo/Config.hpp"
#include "bo/FramePacer.hpp"
#include "bo/FrameTelemetry.hpp"
#include "bo/HeadlessPolicy.hpp"
#include "bo/MapsProbe.hpp"

#include <pl/Logger.hpp>
#include <pl/memory/Hook.hpp>

namespace bo {

struct HookInstallSummary {
    bool vulkan_hooks_active = false;
    bool gles_hooks_active = false;
    bool egl_swap_hook_active = false;
    bool gles_draw_hooks_active = false;
    bool gles_hooks_yielded = false;
    std::size_t installed_hook_count = 0;
    std::string note{};
};

// Runtime Layer 1 graphics hook coordinator for Android (arm64-v8a).
// Resolves libEGL.so, libGLESv2.so/libGLESv3.so, and libvulkan.so dynamically
// via dlopen(RTLD_NOLOAD) + dlsym (zero DT_NEEDED graphics dependencies, zero
// libminecraftpe.so hooks or offsets).
class GraphicsHooks {
  public:
    static GraphicsHooks& instance() noexcept;

    GraphicsHooks(const GraphicsHooks&) = delete;
    GraphicsHooks& operator=(const GraphicsHooks&) = delete;

    HookInstallSummary install(const OptimizerConfig& config,
                               const MapsProbeResult& probe,
                               pl::log::Logger& logger);

    // One-time idempotent late-attach attempt after boot grace if graphics
    // libraries were not yet loaded during initial enable().
    HookInstallSummary tryLateAttach(const OptimizerConfig& config,
                                     const MapsProbeResult& probe,
                                     pl::log::Logger& logger);

    void uninstall(pl::log::Logger& logger) noexcept;

    void setManualBlackout(bool enabled) noexcept;
    [[nodiscard]] bool isManualBlackoutActive() const noexcept;
    [[nodiscard]] bool isHeadlessBypassEngaged() const noexcept;

    [[nodiscard]] bool hasAnyBackendHooks() const noexcept;
    [[nodiscard]] bool isVulkanActive() const noexcept;
    [[nodiscard]] bool isGlesActive() const noexcept;
    [[nodiscard]] bool isEglSwapActive() const noexcept;
    [[nodiscard]] bool isGlesDrawActive() const noexcept;
    [[nodiscard]] bool isGlesYielded() const noexcept;

    [[nodiscard]] TelemetrySnapshot telemetrySnapshot() const;

  private:
    GraphicsHooks() = default;

    void configureRuntimePolicyLocked(const OptimizerConfig& config,
                                      const MapsProbeResult& probe);
    void installVulkanHooksLocked(pl::log::Logger& logger);
    void installGlesHooksLocked(const MapsProbeResult& probe, pl::log::Logger& logger);
    void syncTelemetryContextLocked();

    int64_t paceCurrentFrame(int targetFps, bool preciseSpin, uint64_t wakeEpoch) noexcept;
    FrameAction advanceFrameActionForPresent(uint64_t& outCompletedPresentIdx) noexcept;

    static int64_t monotonicNowNs() noexcept;

    mutable std::mutex mInstallMutex;
    std::vector<pl::memory::HookHandle> mHandles;

    std::atomic<bool> mHooksActive{false};
    std::atomic<bool> mStopRequested{false};
    std::atomic<bool> mManualBlackoutRequested{false};
    std::atomic<bool> mHeadlessBypassEngaged{false};
    std::atomic<bool> mBypassDrawsActive{false};
    std::atomic<bool> mBlackoutClearActive{false};
    std::atomic<bool> mCurrentFrameIsPreview{false};
    std::atomic<int> mCurrentFrameTargetFps{0};
    std::atomic<bool> mHeadlessDelayActive{false};
    std::atomic<int> mHeadlessDelayRemainingSeconds{0};

    std::atomic<bool> mVulkanHooksInstalled{false};
    std::atomic<bool> mGlesHooksInstalled{false};
    std::atomic<bool> mEglSwapHookInstalled{false};
    std::atomic<bool> mGlesDrawHooksInstalled{false};
    std::atomic<bool> mGlesHooksYielded{false};
    std::atomic<int> mInFlightDetours{0};
    std::atomic<uint64_t> mPresentCounter{0};
    std::atomic<int64_t> mFirstEligiblePresentNs{0};
    std::atomic<uint64_t> mWakeEpoch{0};

    // Immutable-while-active policy snapshot read under mPolicyMutex or atomics.
    mutable std::mutex mPolicyMutex;
    std::string mEffectiveProfile{"client"};
    ClientConfig mClientConfig{};
    HostConfig mHostConfig{};

    std::mutex mPacerMutex;
    std::condition_variable mPacerCv;
    FramePacer mFramePacer{};

    FrameTelemetry mTelemetry{};

    // Vulkan RenderPass -> hasColorAttachment tracking (subpass 0 color attachment 0).
    std::mutex mRenderPassMutex;
    std::unordered_map<uint64_t, bool> mRenderPassHasColor;

    // Detour helper access.
    friend struct GraphicsHookDetours;
};

} // namespace bo
