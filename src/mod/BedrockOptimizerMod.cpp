#include "mod/BedrockOptimizerMod.hpp"

#include "bo/FrameTelemetry.hpp"
#include "bo/Version.hpp"
#include "engine/EngineProbeRunner.hpp"
#include "hooks/GraphicsHooks.hpp"
#include "host/HostControls.hpp"

#include <algorithm>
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

BedrockOptimizerMod::~BedrockOptimizerMod() {
    stopDiagnosticsWorker();
    HostControls::instance().shutdown(getSelf().getLogger());
    GraphicsHooks::instance().uninstall(getSelf().getLogger());
}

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
        bool configNeedsSave = !warnings.empty();

        mSafeMode.emplace(self.getDataDir() / "safe_mode_state.json");

        // Non-root one-shot Safe Mode strike reset BEFORE onLoadBegin().
        if (mConfig.safe_mode.reset_strikes_now) {
            if (mSafeMode->resetStrikesManually(kModVersion)) {
                logger.info("Manual Safe Mode reset triggered via safe_mode.reset_strikes_now; "
                            "boot strikes cleared to 0");
            } else {
                logger.warn("Manual Safe Mode reset triggered via safe_mode.reset_strikes_now, "
                            "but failed to persist safe_mode_state.json");
            }
            mConfig.safe_mode.reset_strikes_now = false;
            configNeedsSave = true;
        }

        if (configNeedsSave) {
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

        const std::string_view effectiveProfile = resolveEffectiveProfile(mConfig.profile);
        logger.info("Loaded {} v{} (id={}, enabled={}, profile={} [effective={}], safe_mode={}, "
                    "reason={}, strikes={}/{})",
                    kModName, kModVersion, self.getId(), mConfig.enabled ? "true" : "false",
                    mConfig.profile, effectiveProfile,
                    mSafeModeDecision.active ? "ACTIVE" : "inactive",
                    toString(mSafeModeDecision.reason), mSafeModeDecision.strikes,
                    mConfig.safe_mode.max_boot_strikes);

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

        stopDiagnosticsWorker();
        HostControls::instance().shutdown(logger);
        GraphicsHooks::instance().uninstall(logger);

        if (!mConfig.enabled) {
            logger.info("{} is disabled via config.json; skipping hooks and diagnostics", kModName);
            mEnabled.store(false, std::memory_order_release);
            return true;
        }

        if (mSafeModeActive.load(std::memory_order_acquire)) {
            logger.warn("Safe Mode ACTIVE (reason={}, strikes={}); skipping Layer 1 hooks, "
                        "host controls, and workers",
                        toString(mSafeModeDecision.reason), mSafeModeDecision.strikes);
            mEnabled.store(false, std::memory_order_release);
            return true;
        }

        // Immediate read-only /proc/self/maps diagnostic & coexistence check before hooking.
        const auto initialProbe = probeCurrentProcessMaps(mConfig.coexistence);
        logProbeResult(initialProbe, mConfig, "initial");

        // Install Layer 1 Vulkan / EGL-GLES hooks (strictly respecting two-tier coexistence).
        const auto installSummary =
            GraphicsHooks::instance().install(mConfig, initialProbe, logger);
        const std::string_view effectiveProfile = resolveEffectiveProfile(mConfig.profile);
        const int configuredHostDelayS =
            (effectiveProfile == "host" && mConfig.host.headless_render_bypass &&
             mConfig.host.trigger_mode == "delay")
                ? mConfig.host.headless_delay_seconds
                : 0;
        logger.info("Layer 1 hooks initialized: profile={} trigger_mode={} headless={} "
                    "headless_delay_s={} vulkan={} egl_swap={} gles_draw={} gles_draw_yielded={} "
                    "hooks={}",
                    effectiveProfile, mConfig.host.trigger_mode,
                    (effectiveProfile == "host" && mConfig.host.headless_render_bypass) ? "on"
                                                                                        : "off",
                    configuredHostDelayS,
                    installSummary.vulkan_hooks_active ? "on" : "off",
                    installSummary.egl_swap_hook_active ? "on" : "off",
                    installSummary.gles_draw_hooks_active ? "on" : "off",
                    installSummary.gles_hooks_yielded ? "true" : "false",
                    installSummary.installed_hook_count);
        if (!installSummary.note.empty()) {
            logger.info("Layer 1 hook note: {}", installSummary.note);
        }

        // Initialize Host AMOLED Blackout floating button + double-tap-to-wake (host profile only).
        if (effectiveProfile == "host") {
            HostControls::instance().initialize(mConfig, logger);
        }

        // Snapshot immutable values for the unified joinable boot-grace + probe + telemetry worker.
        const OptimizerConfig configSnapshot = mConfig;
        const std::filesystem::path probeReportPath = self.getDataDir() / "probe_report.json";
        const std::filesystem::path engineProbePath = self.getDataDir() / "engine_probe.json";
        const std::filesystem::path telemetryPath = self.getDataDir() / "telemetry_snapshot.json";
        const int graceSeconds = configSnapshot.safe_mode.boot_grace_seconds;

        {
            std::lock_guard<std::mutex> workerLock(mWorkerMutex);
            mStopRequested = false;
        }

        mWorkerThread = std::thread([this, configSnapshot, probeReportPath, engineProbePath,
                                     telemetryPath, graceSeconds]() {
            try {
                auto& workerLogger = getSelf().getLogger();

                // Phase 1: Boot-grace window (CV-cancellable).
                {
                    std::unique_lock<std::mutex> workerLock(mWorkerMutex);
                    const bool stoppedEarly = mWorkerCv.wait_for(
                        workerLock, std::chrono::seconds(graceSeconds),
                        [this]() { return mStopRequested; });
                    if (stoppedEarly) {
                        return;
                    }
                }

                if (mSafeMode.has_value()) {
                    if (mSafeMode->onBootGraceElapsed()) {
                        workerLogger.info("Boot grace elapsed ({}s); boot strikes reset to 0",
                                          graceSeconds);
                    } else {
                        workerLogger.warn(
                            "Boot grace elapsed ({}s) but failed to persist safe_mode_state.json",
                            graceSeconds);
                    }
                }

                const auto postGraceProbe = probeCurrentProcessMaps(configSnapshot.coexistence);
                logProbeResult(postGraceProbe, configSnapshot, "post_grace");

                if (configSnapshot.diagnostics.dump_probe_report) {
                    if (writeProbeReportAtomically(probeReportPath, postGraceProbe, "post_grace",
                                                   kModVersion, configSnapshot.profile)) {
                        workerLogger.info("Wrote probe report to {}", probeReportPath.string());
                    } else {
                        workerLogger.warn("Failed to write probe report to {}",
                                          probeReportPath.string());
                    }
                }

                // One-time idempotent late-attach if RenderDragon loaded graphics libs lazily.
                auto& hooks = GraphicsHooks::instance();
                const bool needsEglLateAttach =
                    postGraceProbe.has_egl && !hooks.isEglSwapActive();
                const bool needsGlesDrawLateAttach =
                    !postGraceProbe.coexistence.yield_gles_hooks &&
                    (postGraceProbe.has_glesv2 || postGraceProbe.has_glesv3) &&
                    !hooks.isGlesDrawActive();
                const bool needsLateAttach =
                    !hooks.hasAnyBackendHooks() ||
                    (postGraceProbe.has_vulkan && !hooks.isVulkanActive()) ||
                    needsEglLateAttach || needsGlesDrawLateAttach;
                if (needsLateAttach) {
                    const auto lateSummary =
                        hooks.tryLateAttach(configSnapshot, postGraceProbe, workerLogger);
                    const std::string_view workerProfile =
                        resolveEffectiveProfile(configSnapshot.profile);
                    const int workerDelayS =
                        (workerProfile == "host" && configSnapshot.host.headless_render_bypass &&
                         configSnapshot.host.trigger_mode == "delay")
                            ? configSnapshot.host.headless_delay_seconds
                            : 0;
                    workerLogger.info(
                        "Post-grace late-attach result: vulkan={} egl_swap={} gles_draw={} "
                        "gles_draw_yielded={} headless_delay_s={} hooks={}",
                        lateSummary.vulkan_hooks_active ? "on" : "off",
                        lateSummary.egl_swap_hook_active ? "on" : "off",
                        lateSummary.gles_draw_hooks_active ? "on" : "off",
                        lateSummary.gles_hooks_yielded ? "true" : "false",
                        workerDelayS,
                        lateSummary.installed_hook_count);
                }

                // Phase 1.5: Strictly read-only single-pass ARM64 engine xref probe (once).
                if (configSnapshot.diagnostics.dump_engine_probe) {
                    bool stopNow = false;
                    {
                        std::lock_guard<std::mutex> workerLock(mWorkerMutex);
                        stopNow = mStopRequested;
                    }
                    if (stopNow) {
                        return;
                    }
                    (void)runEngineProbeOnce(postGraceProbe, engineProbePath, workerLogger);
                }

                if (!configSnapshot.telemetry.enabled) {
                    return;
                }

                // Write an initial telemetry snapshot right after boot grace.
                const auto initialSnap = hooks.telemetrySnapshot();
                if (!writeTelemetrySnapshotAtomically(telemetryPath, initialSnap, kModVersion)) {
                    workerLogger.warn("Failed to write initial telemetry snapshot to {}",
                                      telemetryPath.string());
                }

                // Phase 2: Unified CV-cancellable periodic telemetry snapshot & logcat loop.
                const auto snapshotPeriod =
                    std::chrono::seconds(configSnapshot.telemetry.snapshot_interval_seconds);
                const auto logPeriod =
                    std::chrono::seconds(configSnapshot.telemetry.log_summary_interval_seconds);

                auto now = std::chrono::steady_clock::now();
                auto nextSnapshotTime = now + snapshotPeriod;
                auto nextLogTime = now + logPeriod;

                while (true) {
                    const auto nextWake = std::min(nextSnapshotTime, nextLogTime);
                    {
                        std::unique_lock<std::mutex> workerLock(mWorkerMutex);
                        if (mWorkerCv.wait_until(workerLock, nextWake,
                                                 [this]() { return mStopRequested; })) {
                            return;
                        }
                    }

                    now = std::chrono::steady_clock::now();
                    const bool dueSnapshot = now >= nextSnapshotTime;
                    const bool dueLog = now >= nextLogTime;
                    if (!dueSnapshot && !dueLog) {
                        continue;
                    }

                    const auto snap = hooks.telemetrySnapshot();
                    if (dueSnapshot) {
                        if (!writeTelemetrySnapshotAtomically(telemetryPath, snap, kModVersion)) {
                            workerLogger.warn("Failed to write telemetry snapshot to {}",
                                              telemetryPath.string());
                        }
                        nextSnapshotTime = now + snapshotPeriod;
                    }
                    if (dueLog) {
                        workerLogger.info("Telemetry: {}", formatTelemetrySummary(snap));
                        nextLogTime = now + logPeriod;
                    }
                }
            } catch (const std::exception& ex) {
                getSelf().getLogger().error("Unhandled exception in diagnostics worker: {}",
                                            ex.what());
            } catch (...) {
                getSelf().getLogger().error("Unknown exception in diagnostics worker");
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
        auto& self = getSelf();
        auto& logger = self.getLogger();

        stopDiagnosticsWorker();

        const bool wasEnabled = mEnabled.exchange(false, std::memory_order_acq_rel);
        if (wasEnabled && mConfig.telemetry.enabled) {
            const auto finalSnap = GraphicsHooks::instance().telemetrySnapshot();
            const auto telemetryPath = self.getDataDir() / "telemetry_snapshot.json";
            if (!writeTelemetrySnapshotAtomically(telemetryPath, finalSnap, kModVersion)) {
                logger.warn("Failed to write final telemetry snapshot to {}",
                            telemetryPath.string());
            }
        }

        HostControls::instance().shutdown(logger);
        GraphicsHooks::instance().uninstall(logger);

        if (wasEnabled && mSafeMode.has_value()) {
            const bool wasSafeMode = mSafeModeActive.load(std::memory_order_acquire);
            if (!mSafeMode->onCleanShutdown(wasSafeMode)) {
                logger.warn("Failed to persist clean shutdown state");
            }
        }

        logger.info("Disabled {} cleanly", kModName);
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
        auto& logger = getSelf().getLogger();

        stopDiagnosticsWorker();
        HostControls::instance().shutdown(logger);
        GraphicsHooks::instance().uninstall(logger);

        mEnabled.store(false, std::memory_order_release);
        mLoaded.store(false, std::memory_order_release);
        mSafeModeActive.store(false, std::memory_order_release);
        mSafeMode.reset();
        mConfigFile.reset();

        logger.info("Unloaded {} cleanly", kModName);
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

void BedrockOptimizerMod::stopDiagnosticsWorker() noexcept {
    try {
        {
            std::lock_guard<std::mutex> workerLock(mWorkerMutex);
            mStopRequested = true;
        }
        mWorkerCv.notify_all();
        if (mWorkerThread.joinable()) {
            mWorkerThread.join();
        }
    } catch (...) {
    }
}

} // namespace bo
