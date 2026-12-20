#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>

#include "bo/MapsProbe.hpp"

namespace bo {

inline constexpr std::size_t kTelemetryRingCapacity = 240;

struct TelemetrySnapshot {
    std::size_t sample_count = 0;
    uint64_t total_presents = 0;
    double avg_fps = 0.0;
    double one_percent_low_fps = 0.0;
    double avg_frame_ms = 0.0;
    double p95_frame_ms = 0.0;
    double p99_frame_ms = 0.0;
    double max_frame_ms = 0.0;
    uint64_t skipped_draw_calls = 0;
    uint64_t preview_frames_rendered = 0;
    int64_t total_paced_wait_ns = 0;
    GraphicsBackend active_backend = GraphicsBackend::Unknown;
    std::string render_thread_name{};
    std::string effective_profile{"client"};
    bool headless_active = false;
    int headless_delay_remaining_seconds = 0;
    bool manual_blackout_requested = false;
    std::string host_trigger_mode{"manual"};
    bool gles_hooks_yielded = false;
    bool vulkan_hooks_active = false;
    bool gles_hooks_active = false;
    bool egl_swap_hook_active = false;
    bool gles_draw_hooks_active = false;
};

class FrameTelemetry {
  public:
    FrameTelemetry() = default;

    void setRuntimeContext(std::string_view effectiveProfile,
                           bool headlessActive,
                           bool glesHooksYielded,
                           bool vulkanHooksActive,
                           bool eglSwapHookActive,
                           bool glesDrawHooksActive,
                           int headlessDelayRemainingSeconds = 0,
                           bool manualBlackoutRequested = false,
                           std::string_view hostTriggerMode = "manual");

    void setHeadlessActive(bool active) noexcept;
    void setHeadlessState(bool active, int delayRemainingSeconds) noexcept;
    void setHostControlState(bool manualBlackoutRequested,
                             std::string_view hostTriggerMode) noexcept;

    // Zero per-frame heap allocations; safe to call from the active render thread.
    void recordPresent(int64_t monotonicNowNs,
                       GraphicsBackend backend,
                       std::string_view renderThreadName,
                       int64_t pacedWaitNs = 0,
                       bool wasPreviewFrame = false) noexcept;

    void recordSkippedDrawCall(uint64_t count = 1) noexcept;

    // Clears rolling frametime ring buffer and mHasLastPresent on blackout enter/exit
    // transitions while preserving cumulative present/draw counters and runtime context.
    void resetSamplesOnly() noexcept;

    void reset();

    [[nodiscard]] TelemetrySnapshot snapshot() const;

  private:
    static constexpr std::size_t kMaxThreadNameLen = 31;
    static constexpr std::size_t kMaxProfileLen = 15;
    static constexpr std::size_t kMaxTriggerModeLen = 15;

    std::atomic<uint64_t> mTotalPresents{0};
    std::atomic<uint64_t> mSkippedDrawCalls{0};
    std::atomic<uint64_t> mPreviewFramesRendered{0};
    std::atomic<int64_t> mTotalPacedWaitNs{0};
    std::atomic<bool> mHeadlessActive{false};
    std::atomic<int> mHeadlessDelayRemainingSeconds{0};
    std::atomic<bool> mManualBlackoutRequested{false};

    mutable std::mutex mMutex;
    std::array<int64_t, kTelemetryRingCapacity> mFrameDeltasNs{};
    std::size_t mWriteIndex = 0;
    std::size_t mSampleCount = 0;
    int64_t mLastPresentNs = 0;
    bool mHasLastPresent = false;

    GraphicsBackend mActiveBackend = GraphicsBackend::Unknown;
    std::array<char, kMaxThreadNameLen + 1> mRenderThreadName{};
    std::array<char, kMaxProfileLen + 1> mEffectiveProfile{'c', 'l', 'i', 'e', 'n', 't', '\0'};
    std::array<char, kMaxTriggerModeLen + 1> mHostTriggerMode{'m', 'a', 'n', 'u', 'a', 'l', '\0'};
    bool mGlesHooksYielded = false;
    bool mVulkanHooksActive = false;
    bool mEglSwapHookActive = false;
    bool mGlesDrawHooksActive = false;
};

[[nodiscard]] std::string formatTelemetrySummary(const TelemetrySnapshot& snapshot);

[[nodiscard]] std::string formatTelemetryJson(const TelemetrySnapshot& snapshot,
                                              std::string_view modVersion,
                                              int indent = 2);

[[nodiscard]] bool writeTelemetrySnapshotAtomically(const std::filesystem::path& outputPath,
                                                    const TelemetrySnapshot& snapshot,
                                                    std::string_view modVersion);

} // namespace bo
