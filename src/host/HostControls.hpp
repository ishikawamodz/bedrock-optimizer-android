#pragma once

#include <atomic>
#include <mutex>

#include "bo/Config.hpp"
#include "bo/DoubleTapDetector.hpp"

#include <pl/Logger.hpp>

namespace bo {

// Host-profile AMOLED Blackout UI controls & touch double-tap-to-wake coordinator.
// Uses ONLY verified public <pl/ModMenu.hpp> and <pl/Input.hpp> APIs.
class HostControls {
  public:
    static HostControls& instance() noexcept;

    HostControls(const HostControls&) = delete;
    HostControls& operator=(const HostControls&) = delete;

    void initialize(const OptimizerConfig& config, pl::log::Logger& logger) noexcept;
    void shutdown(pl::log::Logger& logger) noexcept;

    [[nodiscard]] bool isActive() const noexcept;

  private:
    HostControls() = default;

    std::mutex mLifecycleMutex;
    std::mutex mDetectorMutex;
    DoubleTapDetector mDoubleTapDetector{};

    std::atomic<bool> mInputActive{false};
    std::atomic<bool> mDoubleTapToWake{true};
    std::atomic<int> mDoubleTapWindowMs{400};

    bool mTouchCallbackRegistered = false;
    bool mModuleRegistered = false;
    bool mButtonRegistered = false;
};

} // namespace bo
