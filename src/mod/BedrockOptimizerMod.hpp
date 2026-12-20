#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

#include "bo/Config.hpp"
#include "bo/MapsProbe.hpp"
#include "bo/SafeMode.hpp"
#include "mod/ConfigSchema.hpp"

#include <pl/Mod.hpp>

namespace bo {

class BedrockOptimizerMod {
  public:
    static BedrockOptimizerMod& instance();

    BedrockOptimizerMod();
    ~BedrockOptimizerMod();

    BedrockOptimizerMod(const BedrockOptimizerMod&) = delete;
    BedrockOptimizerMod& operator=(const BedrockOptimizerMod&) = delete;

    [[nodiscard]] ll::mod::NativeMod& getSelf() const noexcept { return mSelf; }

    bool load();
    bool enable();
    bool disable();
    bool unload();

  private:
    void logProbeResult(const MapsProbeResult& result, const OptimizerConfig& config,
                        const char* stageLabel) const;
    void stopBootGraceWorker() noexcept;

    ll::mod::NativeMod& mSelf;
    OptimizerConfig mConfig{};
    std::optional<pl::config::ConfigFile<OptimizerConfig>> mConfigFile;
    std::optional<SafeModeController> mSafeMode;
    SafeModeDecision mSafeModeDecision{};

    std::atomic<bool> mLoaded{false};
    std::atomic<bool> mEnabled{false};
    std::atomic<bool> mSafeModeActive{false};

    std::mutex mLifecycleMutex;
    std::mutex mBootGraceMutex;
    std::condition_variable mBootGraceCv;
    bool mStopRequested{false};
    std::thread mBootGraceThread;
};

} // namespace bo
