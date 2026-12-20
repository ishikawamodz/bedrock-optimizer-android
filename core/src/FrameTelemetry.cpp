#include "bo/FrameTelemetry.hpp"

#include "bo/SafeMode.hpp"
#include "bo/Version.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <string>

#include <nlohmann/json.hpp>

namespace bo {

namespace {

using OrderedJson = nlohmann::ordered_json;

template <std::size_t N>
void copyTruncated(std::array<char, N>& dst, std::string_view src) noexcept {
    static_assert(N > 0);
    const std::size_t copyLen = std::min(src.size(), N - 1);
    if (copyLen > 0) {
        std::memcpy(dst.data(), src.data(), copyLen);
    }
    dst[copyLen] = '\0';
}

double roundTo(double value, int decimals) {
    if (!std::isfinite(value)) {
        return 0.0;
    }
    const double factor = std::pow(10.0, decimals);
    return std::round(value * factor) / factor;
}

std::size_t nearestRankIndex(std::size_t count, double quantile) noexcept {
    if (count <= 1) {
        return 0;
    }
    const double rank = std::ceil(quantile * static_cast<double>(count));
    if (rank <= 1.0) {
        return 0;
    }
    const std::size_t idx = static_cast<std::size_t>(rank) - 1;
    return std::min(count - 1, idx);
}

} // namespace

void FrameTelemetry::setRuntimeContext(std::string_view effectiveProfile,
                                       bool headlessActive,
                                       bool glesHooksYielded,
                                       bool vulkanHooksActive,
                                       bool eglSwapHookActive,
                                       bool glesDrawHooksActive,
                                       int headlessDelayRemainingSeconds,
                                       bool manualBlackoutRequested,
                                       std::string_view hostTriggerMode) {
    mHeadlessActive.store(headlessActive, std::memory_order_release);
    mHeadlessDelayRemainingSeconds.store(std::max(0, headlessDelayRemainingSeconds),
                                         std::memory_order_release);
    mManualBlackoutRequested.store(manualBlackoutRequested, std::memory_order_release);
    std::lock_guard<std::mutex> lock(mMutex);
    copyTruncated(mEffectiveProfile, effectiveProfile.empty() ? "client" : effectiveProfile);
    copyTruncated(mHostTriggerMode, hostTriggerMode.empty() ? "manual" : hostTriggerMode);
    mGlesHooksYielded = glesHooksYielded;
    mVulkanHooksActive = vulkanHooksActive;
    mEglSwapHookActive = eglSwapHookActive;
    mGlesDrawHooksActive = glesDrawHooksActive;
}

void FrameTelemetry::setHeadlessActive(bool active) noexcept {
    mHeadlessActive.store(active, std::memory_order_release);
}

void FrameTelemetry::setHeadlessState(bool active, int delayRemainingSeconds) noexcept {
    mHeadlessActive.store(active, std::memory_order_release);
    mHeadlessDelayRemainingSeconds.store(std::max(0, delayRemainingSeconds),
                                         std::memory_order_release);
}

void FrameTelemetry::setHostControlState(bool manualBlackoutRequested,
                                         std::string_view hostTriggerMode) noexcept {
    mManualBlackoutRequested.store(manualBlackoutRequested, std::memory_order_release);
    try {
        std::lock_guard<std::mutex> lock(mMutex);
        copyTruncated(mHostTriggerMode, hostTriggerMode.empty() ? "manual" : hostTriggerMode);
    } catch (...) {
    }
}

void FrameTelemetry::recordPresent(int64_t monotonicNowNs,
                                   GraphicsBackend backend,
                                   std::string_view renderThreadName,
                                   int64_t pacedWaitNs,
                                   bool wasPreviewFrame) noexcept {
    mTotalPresents.fetch_add(1, std::memory_order_relaxed);
    if (wasPreviewFrame) {
        mPreviewFramesRendered.fetch_add(1, std::memory_order_relaxed);
    }
    if (pacedWaitNs > 0) {
        mTotalPacedWaitNs.fetch_add(pacedWaitNs, std::memory_order_relaxed);
    }

    try {
        std::lock_guard<std::mutex> lock(mMutex);
        if (backend != GraphicsBackend::Unknown) {
            mActiveBackend = backend;
        }
        if (!renderThreadName.empty()) {
            copyTruncated(mRenderThreadName, renderThreadName);
        }

        if (mHasLastPresent) {
            const int64_t deltaNs = monotonicNowNs - mLastPresentNs;
            if (deltaNs > 0) {
                mFrameDeltasNs[mWriteIndex] = deltaNs;
                mWriteIndex = (mWriteIndex + 1) % kTelemetryRingCapacity;
                if (mSampleCount < kTelemetryRingCapacity) {
                    ++mSampleCount;
                }
            }
        }
        mLastPresentNs = monotonicNowNs;
        mHasLastPresent = true;
    } catch (...) {
    }
}

void FrameTelemetry::recordSkippedDrawCall(uint64_t count) noexcept {
    mSkippedDrawCalls.fetch_add(count, std::memory_order_relaxed);
}

void FrameTelemetry::resetSamplesOnly() noexcept {
    try {
        std::lock_guard<std::mutex> lock(mMutex);
        mFrameDeltasNs.fill(0);
        mWriteIndex = 0;
        mSampleCount = 0;
        mLastPresentNs = 0;
        mHasLastPresent = false;
    } catch (...) {
    }
}

void FrameTelemetry::reset() {
    mTotalPresents.store(0, std::memory_order_relaxed);
    mSkippedDrawCalls.store(0, std::memory_order_relaxed);
    mPreviewFramesRendered.store(0, std::memory_order_relaxed);
    mTotalPacedWaitNs.store(0, std::memory_order_relaxed);
    mManualBlackoutRequested.store(false, std::memory_order_release);

    std::lock_guard<std::mutex> lock(mMutex);
    mFrameDeltasNs.fill(0);
    mWriteIndex = 0;
    mSampleCount = 0;
    mLastPresentNs = 0;
    mHasLastPresent = false;
    mActiveBackend = GraphicsBackend::Unknown;
    mRenderThreadName[0] = '\0';
}

TelemetrySnapshot FrameTelemetry::snapshot() const {
    TelemetrySnapshot out{};
    out.total_presents = mTotalPresents.load(std::memory_order_relaxed);
    out.skipped_draw_calls = mSkippedDrawCalls.load(std::memory_order_relaxed);
    out.preview_frames_rendered = mPreviewFramesRendered.load(std::memory_order_relaxed);
    out.total_paced_wait_ns = mTotalPacedWaitNs.load(std::memory_order_relaxed);
    out.headless_active = mHeadlessActive.load(std::memory_order_acquire);
    out.headless_delay_remaining_seconds =
        mHeadlessDelayRemainingSeconds.load(std::memory_order_acquire);
    out.manual_blackout_requested = mManualBlackoutRequested.load(std::memory_order_acquire);

    std::array<int64_t, kTelemetryRingCapacity> samples{};
    std::size_t sampleCount = 0;

    {
        std::lock_guard<std::mutex> lock(mMutex);
        sampleCount = mSampleCount;
        if (sampleCount > 0) {
            std::copy_n(mFrameDeltasNs.begin(), sampleCount, samples.begin());
        }
        out.active_backend = mActiveBackend;
        out.render_thread_name = mRenderThreadName.data();
        out.effective_profile = mEffectiveProfile.data();
        out.host_trigger_mode = mHostTriggerMode.data();
        out.gles_hooks_yielded = mGlesHooksYielded;
        out.vulkan_hooks_active = mVulkanHooksActive;
        out.egl_swap_hook_active = mEglSwapHookActive;
        out.gles_draw_hooks_active = mGlesDrawHooksActive;
        out.gles_hooks_active = mEglSwapHookActive || mGlesDrawHooksActive;
    }

    out.sample_count = sampleCount;
    if (sampleCount == 0) {
        return out;
    }

    std::sort(samples.begin(), samples.begin() + static_cast<std::ptrdiff_t>(sampleCount));

    long double totalNs = 0.0L;
    for (std::size_t i = 0; i < sampleCount; ++i) {
        totalNs += static_cast<long double>(samples[i]);
    }

    const double avgNs = static_cast<double>(totalNs / static_cast<long double>(sampleCount));
    if (avgNs > 0.0) {
        out.avg_frame_ms = avgNs / 1.0e6;
        out.avg_fps = 1.0e9 / avgNs;
    }

    const std::size_t p95Idx = nearestRankIndex(sampleCount, 0.95);
    const std::size_t p99Idx = nearestRankIndex(sampleCount, 0.99);
    out.p95_frame_ms = static_cast<double>(samples[p95Idx]) / 1.0e6;
    out.p99_frame_ms = static_cast<double>(samples[p99Idx]) / 1.0e6;
    out.max_frame_ms = static_cast<double>(samples[sampleCount - 1]) / 1.0e6;

    // 1% low FPS = average FPS of the slowest 1% of frames (at least 1 frame).
    const std::size_t slowCount = std::max<std::size_t>(1, (sampleCount + 99) / 100);
    long double slowSumNs = 0.0L;
    for (std::size_t i = sampleCount - slowCount; i < sampleCount; ++i) {
        slowSumNs += static_cast<long double>(samples[i]);
    }
    const double slowAvgNs = static_cast<double>(slowSumNs / static_cast<long double>(slowCount));
    if (slowAvgNs > 0.0) {
        out.one_percent_low_fps = 1.0e9 / slowAvgNs;
    }

    return out;
}

std::string formatTelemetrySummary(const TelemetrySnapshot& snapshot) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1)
        << "backend=" << toString(snapshot.active_backend)
        << " profile=" << snapshot.effective_profile
        << " trigger=" << (snapshot.host_trigger_mode.empty() ? "manual" : snapshot.host_trigger_mode)
        << " manual_blackout=" << (snapshot.manual_blackout_requested ? "on" : "off")
        << " headless=" << (snapshot.headless_active ? "on" : "off")
        << " headless_delay_s=" << snapshot.headless_delay_remaining_seconds
        << " fps=" << snapshot.avg_fps
        << " 1%low=" << snapshot.one_percent_low_fps
        << std::setprecision(2)
        << " avg_ms=" << snapshot.avg_frame_ms
        << " p95_ms=" << snapshot.p95_frame_ms
        << " p99_ms=" << snapshot.p99_frame_ms
        << " presents=" << snapshot.total_presents
        << " skipped_draws=" << snapshot.skipped_draw_calls
        << " previews=" << snapshot.preview_frames_rendered
        << " thread=" << (snapshot.render_thread_name.empty() ? "unknown" : snapshot.render_thread_name)
        << " hooks[vk=" << (snapshot.vulkan_hooks_active ? "on" : "off")
        << ",gles=" << (snapshot.gles_hooks_active ? "on" : "off")
        << ",egl_swap=" << (snapshot.egl_swap_hook_active ? "on" : "off")
        << ",gles_draw=" << (snapshot.gles_draw_hooks_active ? "on" : "off")
        << ",gles_yield=" << (snapshot.gles_hooks_yielded ? "true" : "false") << "]";
    return oss.str();
}

std::string formatTelemetryJson(const TelemetrySnapshot& snapshot,
                                std::string_view modVersion,
                                int indent) {
    const OrderedJson json{
        {"mod_id", std::string(kModId)},
        {"mod_version", std::string(modVersion)},
        {"effective_profile", snapshot.effective_profile},
        {"host_trigger_mode",
         snapshot.host_trigger_mode.empty() ? std::string("manual") : snapshot.host_trigger_mode},
        {"manual_blackout_requested", snapshot.manual_blackout_requested},
        {"headless_active", snapshot.headless_active},
        {"headless_delay_remaining_seconds", snapshot.headless_delay_remaining_seconds},
        {"active_backend", std::string(toString(snapshot.active_backend))},
        {"render_thread_name", snapshot.render_thread_name},
        {"hooks",
         OrderedJson{
             {"vulkan_hooks_active", snapshot.vulkan_hooks_active},
             {"gles_hooks_active", snapshot.gles_hooks_active},
             {"egl_swap_hook_active", snapshot.egl_swap_hook_active},
             {"gles_draw_hooks_active", snapshot.gles_draw_hooks_active},
             {"gles_hooks_yielded", snapshot.gles_hooks_yielded},
         }},
        {"frames",
         OrderedJson{
             {"sample_count", snapshot.sample_count},
             {"total_presents", snapshot.total_presents},
             {"avg_fps", roundTo(snapshot.avg_fps, 2)},
             {"one_percent_low_fps", roundTo(snapshot.one_percent_low_fps, 2)},
             {"avg_frame_ms", roundTo(snapshot.avg_frame_ms, 3)},
             {"p95_frame_ms", roundTo(snapshot.p95_frame_ms, 3)},
             {"p99_frame_ms", roundTo(snapshot.p99_frame_ms, 3)},
             {"max_frame_ms", roundTo(snapshot.max_frame_ms, 3)},
         }},
        {"bypass",
         OrderedJson{
             {"skipped_draw_calls", snapshot.skipped_draw_calls},
             {"preview_frames_rendered", snapshot.preview_frames_rendered},
             {"total_paced_wait_ms", roundTo(static_cast<double>(snapshot.total_paced_wait_ns) / 1.0e6, 3)},
         }},
    };
    return json.dump(indent) + "\n";
}

bool writeTelemetrySnapshotAtomically(const std::filesystem::path& outputPath,
                                      const TelemetrySnapshot& snapshot,
                                      std::string_view modVersion) {
    return writeFileAtomically(outputPath, formatTelemetryJson(snapshot, modVersion, 2));
}

} // namespace bo
