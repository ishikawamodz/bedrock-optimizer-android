#include "mod/BedrockOptimizerMod.hpp"

#include "bo/Version.hpp"

#include <chrono>
#include <exception>
#include <filesystem>
#include <string>

namespace bo {

BedrockOptimizerMod& BedrockOptimizerMod::instance() {
    static BedrockOptimizerMod modInstance;
    return modInstance;
}

BedrockOptimizerMod::BedrockOptimizerMod() : mSelf(*ll::mod::NativeMod::current()) {}

BedrockOptimizerMod::~BedrockOptimizerMod() { stopBootGraceWorker(); }

bool BedrockOptimizerMod::load() {
    try {
        std::lock_guard<std::mutex> lifecycleLock(mLifecycleMutex);
        auto& self = getSelf();
        auto& logger = self.getLogger();

        std::error_code ec;
        std::filesystem::create_directories(self.getDataDir(), ec);
        if (ec) {
            logger.error("Failed to create data directory {}: {}", self.getDataDir().string(),
                         ec.message());
            return false;
        }

        std::filesystem::create_directories(self.getConfigDir(), ec);
        if (ec) {
            logger.error("Failed to create config directory {}: {}", self.getConfigDir().string(),
                         ec.message());
            return false;
        }

        mConfigFile.emplace();
        if (!mConfigFile->load()) {
            logger.error("Failed to load config from {}", mConfigFile->configPath().string());
            return false;
        }

        mConfig = mConfigFile->value();
        const auto warnings = validateAndNormalize(mConfig);
        for (const auto& warning : warnings) {
            logger.warn("Config normalization: {}", warning);
        }
        if (!warnings.empty()) {
            mConfigFile->value() = mConfig;
            if (!mConfigFile->save()) {
                logger.warn("Failed to persist normalized config to {}",
                            mConfigFile->configPath().string());
            }
        }
        if (!mConfigFile->schemaPath().empty() &&
            !writeFileAtomically(mConfigFile->schemaPath(), generateConfigSchemaJson(2))) {
            logger.warn("Failed to sync canonical config schema to {}",
                        mConfigFile->schemaPath().string());
        }

        mSafeMode.emplace(self.getDataDir() / "safe_mode_state.json");
        if (mConfig.enabled) {
            mSafeModeDecision = mSafeMode->onLoadBegin(
                kModVersion, mConfig.safe_mode.max_boot_strikes, mConfig.safe_mode.force_safe_mode);
        } else {
            mSafeModeDecision = SafeModeDecision{
                .active = false,
                .strikes = 0,
                .reason = SafeModeReason::NormalBoot,
                .diagnostic_note = "Mod disabled via config.json; boot strikes not incremented",
            };
        }
        mSafeModeActive.store(mSafeModeDecision.active, std::memory_order_release);

        if (!mSafeModeDecision.diagnostic_note.empty()) {
            logger.info("Safe Mode state note: {}", mSafeModeDecision.diagnostic_note);
        }

        logger.info("Loaded {} v{} (id={}, enabled={}, profile={}, safe_mode={}, reason={}, "
                    "strikes={}/{})",
                    kModName, kModVersion, self.getId(), mConfig.enabled ? "true" : "false",
                    mConfig.profile, mSafeModeDecision.active ? "ACTIVE" : "inactive",
                    toString(mSafeModeDecision.reason), mSafeModeDecision.strikes,
                    mConfig.safe_mode.max_boot_strikes);
        logger.info("Milestone L0 foundation active: zero-hook read-only diagnostics mode");

        mLoaded.store(true, std::memory_order_release);
        return true;
    } catch (const std::exception& ex) {
        getSelf().getLogger().error("Unhandled exception in load(): {}", ex.what());
        return false;
    } catch (...) {
        getSelf().getLogger().error("Unknown exception in load()");
        return false;
    }
}

bool BedrockOptimizerMod::enable() {
    try {
        std::lock_guard<std::mutex> lifecycleLock(mLifecycleMutex);
        auto& self = getSelf();
        auto& logger = self.getLogger();

        if (!mLoaded.load(std::memory_order_acquire)) {
            logger.error("enable() called before successful load()");
            return false;
        }

        stopBootGraceWorker();

        if (!mConfig.enabled) {
            logger.info("{} is disabled via config.json; skipping startup probes", kModName);
            mEnabled.store(false, std::memory_order_release);
            return true;
        }

        if (mSafeModeActive.load(std::memory_order_acquire)) {
            logger.warn("Safe Mode ACTIVE (reason={}, strikes={}); skipping runtime probes and "
                        "workers",
                        toString(mSafeModeDecision.reason), mSafeModeDecision.strikes);
            mEnabled.store(false, std::memory_order_release);
            return true;
        }

        // Immediate read-only /proc/self/maps diagnostic probe at mod enable time.
        const auto initialProbe = probeCurrentProcessMaps(mConfig.coexistence);
        logProbeResult(initialProbe, mConfig, "initial");

        // Snapshot immutable values for the joinable boot-grace worker so it never
        // needs mLifecycleMutex and cannot race with disable()/unload().
        const OptimizerConfig configSnapshot = mConfig;
        const std::filesystem::path reportPath = self.getDataDir() / "probe_report.json";
        const int graceSeconds = configSnapshot.safe_mode.boot_grace_seconds;

        {
            std::lock_guard<std::mutex> graceLock(mBootGraceMutex);
            mStopRequested = false;
        }

        mBootGraceThread = std::thread([this, configSnapshot, reportPath, graceSeconds]() {
            try {
                std::unique_lock<std::mutex> graceLock(mBootGraceMutex);
                const bool stoppedEarly = mBootGraceCv.wait_for(
                    graceLock, std::chrono::seconds(graceSeconds),
                    [this]() { return mStopRequested; });
                if (stoppedEarly) {
                    return;
                }
                graceLock.unlock();

                if (mSafeMode.has_value()) {
                    if (mSafeMode->onBootGraceElapsed()) {
                        getSelf().getLogger().info(
                            "Boot grace elapsed ({}s); boot strikes reset to 0", graceSeconds);
                    } else {
                        getSelf().getLogger().warn(
                            "Boot grace elapsed ({}s) but failed to persist safe_mode_state.json",
                            graceSeconds);
                    }
                }

                const auto postGraceProbe = probeCurrentProcessMaps(configSnapshot.coexistence);
                logProbeResult(postGraceProbe, configSnapshot, "post_grace");

                if (configSnapshot.diagnostics.dump_probe_report) {
                    if (writeProbeReportAtomically(reportPath, postGraceProbe, "post_grace",
                                                   kModVersion, configSnapshot.profile)) {
                        getSelf().getLogger().info("Wrote probe report to {}", reportPath.string());
                    } else {
                        getSelf().getLogger().warn("Failed to write probe report to {}",
                                                   reportPath.string());
                    }
                }
            } catch (const std::exception& ex) {
                getSelf().getLogger().error("Unhandled exception in boot-grace worker: {}",
                                            ex.what());
            } catch (...) {
                getSelf().getLogger().error("Unknown exception in boot-grace worker");
            }
        });

        mEnabled.store(true, std::memory_order_release);
        return true;
    } catch (const std::exception& ex) {
        getSelf().getLogger().error("Unhandled exception in enable(): {}", ex.what());
        return false;
    } catch (...) {
        getSelf().getLogger().error("Unknown exception in enable()");
        return false;
    }
}

bool BedrockOptimizerMod::disable() {
    try {
        std::lock_guard<std::mutex> lifecycleLock(mLifecycleMutex);
        stopBootGraceWorker();

        const bool wasEnabled = mEnabled.exchange(false, std::memory_order_acq_rel);
        if (wasEnabled && mSafeMode.has_value()) {
            const bool wasSafeMode = mSafeModeActive.load(std::memory_order_acquire);
            if (!mSafeMode->onCleanShutdown(wasSafeMode)) {
                getSelf().getLogger().warn("Failed to persist clean shutdown state");
            }
        }

        getSelf().getLogger().info("Disabled {} cleanly", kModName);
        return true;
    } catch (const std::exception& ex) {
        getSelf().getLogger().error("Unhandled exception in disable(): {}", ex.what());
        return false;
    } catch (...) {
        getSelf().getLogger().error("Unknown exception in disable()");
        return false;
    }
}

bool BedrockOptimizerMod::unload() {
    try {
        std::lock_guard<std::mutex> lifecycleLock(mLifecycleMutex);
        stopBootGraceWorker();

        mEnabled.store(false, std::memory_order_release);
        mLoaded.store(false, std::memory_order_release);
        mSafeModeActive.store(false, std::memory_order_release);
        mSafeMode.reset();
        mConfigFile.reset();

        getSelf().getLogger().info("Unloaded {} cleanly", kModName);
        return true;
    } catch (const std::exception& ex) {
        getSelf().getLogger().error("Unhandled exception in unload(): {}", ex.what());
        return false;
    } catch (...) {
        getSelf().getLogger().error("Unknown exception in unload()");
        return false;
    }
}

void BedrockOptimizerMod::logProbeResult(const MapsProbeResult& result,
                                         const OptimizerConfig& config,
                                         const char* stageLabel) const {
    auto& logger = getSelf().getLogger();
    if (config.diagnostics.log_graphics_probe) {
        logger.info("MapsProbe [{}]: {}", stageLabel, formatProbeSummary(result));
    }
    if (config.diagnostics.log_mod_conflicts && !result.coexistence.detected_mods.empty()) {
        std::string modsList;
        for (std::size_t i = 0; i < result.coexistence.detected_mods.size(); ++i) {
            if (i > 0) {
                modsList += ", ";
            }
            modsList += result.coexistence.detected_mods[i];
        }
        logger.warn("Co-loaded mod(s) detected [{}]: {} (yield_gles_hooks={})", stageLabel,
                    modsList, result.coexistence.yield_gles_hooks ? "true" : "false");
    }
}

void BedrockOptimizerMod::stopBootGraceWorker() noexcept {
    try {
        {
            std::lock_guard<std::mutex> graceLock(mBootGraceMutex);
            mStopRequested = true;
        }
        mBootGraceCv.notify_all();
        if (mBootGraceThread.joinable()) {
            mBootGraceThread.join();
        }
    } catch (...) {
    }
}

} // namespace bo
