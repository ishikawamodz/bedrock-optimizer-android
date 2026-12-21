#include "host/HostControls.hpp"

#include "bo/Version.hpp"
#include "hooks/GraphicsHooks.hpp"

#include <chrono>
#include <string>
#include <string_view>

#include <pl/Input.hpp>
#include <pl/Mod.hpp>
#include <pl/ModMenu.hpp>

namespace bo {

namespace {

constexpr const char* kBlackoutModuleId = "bedrock_optimizer.host_blackout";
constexpr const char* kBlackoutButtonId = "bedrock_optimizer.blackout_btn";
constexpr const char* kBlackoutConfigKey = "blackout_active";
// Android MotionEvent.ACTION_DOWN (primary pointer touch down).
constexpr int kAndroidActionDown = 0;

[[nodiscard]] int64_t monotonicNowMs() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

void logInfoSafe(std::string_view message) noexcept {
    try {
        if (auto mod = ll::mod::NativeMod::current()) {
            mod->getLogger().info("{}", message);
        }
    } catch (...) {
    }
}

} // namespace

HostControls& HostControls::instance() noexcept {
    static HostControls singleton;
    return singleton;
}

void HostControls::initialize(const OptimizerConfig& config, pl::log::Logger& logger) noexcept {
    try {
        std::lock_guard<std::mutex> lock(mLifecycleMutex);

        // Reset any previous registration cleanly before re-initializing.
        mInputActive.store(false, std::memory_order_release);
        if (mButtonRegistered) {
            pl::modmenu::unregisterButton(kBlackoutButtonId);
            mButtonRegistered = false;
        }
        if (mModuleRegistered) {
            pl::modmenu::unregisterModule(kBlackoutModuleId);
            mModuleRegistered = false;
        }

        const std::string_view effectiveProfile = resolveEffectiveProfile(config.profile);
        if (!config.enabled || effectiveProfile != "host" || !config.host.headless_render_bypass) {
            logger.info("HostControls: inactive (profile={} headless_bypass={})", effectiveProfile,
                        config.host.headless_render_bypass ? "true" : "false");
            return;
        }

        {
            std::lock_guard<std::mutex> detLock(mDetectorMutex);
            mDoubleTapDetector.reset();
        }
        mDoubleTapToWake.store(config.host.double_tap_to_wake, std::memory_order_release);
        mDoubleTapWindowMs.store(config.host.double_tap_window_ms, std::memory_order_release);

        // Register process-wide touch callback once and gate strictly behind mInputActive
        // so disable()/unload() immediately renders it a non-consuming O(1) pass-through.
        if (!mTouchCallbackRegistered) {
            pl::input::registerTouchCallback([](const pl::input::TouchEvent& event) noexcept -> bool {
                try {
                    auto& controls = HostControls::instance();
                    if (!controls.mInputActive.load(std::memory_order_acquire)) {
                        return false;
                    }
                    if (!controls.mDoubleTapToWake.load(std::memory_order_acquire)) {
                        return false;
                    }
                    auto& hooks = GraphicsHooks::instance();
                    // NEVER consume or inspect normal gameplay touches when blackout is off.
                    if (!hooks.isHeadlessBypassEngaged()) {
                        return false;
                    }
                    if (event.action != kAndroidActionDown) {
                        return false;
                    }

                    const int64_t nowMs = monotonicNowMs();
                    const int windowMs =
                        controls.mDoubleTapWindowMs.load(std::memory_order_acquire);
                    bool triggered = false;
                    {
                        std::lock_guard<std::mutex> detLock(controls.mDetectorMutex);
                        triggered = controls.mDoubleTapDetector.onTouchDown(
                            event.pointerId, event.x, event.y, nowMs, windowMs);
                    }
                    if (triggered) {
                        hooks.setManualBlackout(false);
                        logInfoSafe("HostControls: double-tap wake triggered; AMOLED blackout disabled");
                        return true;
                    }
                    return false;
                } catch (...) {
                    return false;
                }
            });
            mTouchCallbackRegistered = true;
        }

        mInputActive.store(true, std::memory_order_release);

        if (config.host.show_blackout_button) {
            std::string modId(kModId);
            if (auto currentMod = ll::mod::NativeMod::current()) {
                if (const auto& resolvedId = currentMod->getId(); !resolvedId.empty()) {
                    modId = resolvedId;
                }
            }

            // LeviLauncher v1.7.8 requires an enabled parent ModuleInfo matching button.moduleId
            // before ExternalButtonOverlay displays the floating button.
            mModuleRegistered =
                pl::modmenu::ModuleBuilder(kBlackoutModuleId, "AMOLED Blackout")
                    .modId(modId)
                    .description("Host manual #000000 AMOLED blackout control and floating button.")
                    .defaultEnabled(true)
                    .config(kBlackoutConfigKey, "AMOLED Blackout Active",
                            pl::modmenu::ConfigType::Toggle, "false")
                    .onToggle([](std::string_view, bool enabled) noexcept {
                        try {
                            auto& controls = HostControls::instance();
                            if (!controls.mInputActive.load(std::memory_order_acquire)) {
                                return;
                            }
                            if (!enabled) {
                                GraphicsHooks::instance().setManualBlackout(false);
                                std::lock_guard<std::mutex> detLock(controls.mDetectorMutex);
                                controls.mDoubleTapDetector.reset();
                                logInfoSafe("HostControls: ModMenu module disabled; AMOLED blackout cleared");
                            }
                        } catch (...) {
                        }
                    })
                    .onConfigChanged([](std::string_view, std::string_view key,
                                        std::string_view value) noexcept {
                        try {
                            auto& controls = HostControls::instance();
                            if (!controls.mInputActive.load(std::memory_order_acquire)) {
                                return;
                            }
                            if (key == kBlackoutConfigKey) {
                                const bool enableBlackout = (value == "true" || value == "1");
                                GraphicsHooks::instance().setManualBlackout(enableBlackout);
                                {
                                    std::lock_guard<std::mutex> detLock(controls.mDetectorMutex);
                                    controls.mDoubleTapDetector.reset();
                                }
                                logInfoSafe(enableBlackout
                                                ? "HostControls: ModMenu toggle enabled AMOLED blackout"
                                                : "HostControls: ModMenu toggle disabled AMOLED blackout");
                            }
                        } catch (...) {
                        }
                    })
                    .registerModule();

            if (mModuleRegistered) {
                // Use Click behavior so C++ owns the authoritative toggle state and never desyncs
                // with ExternalButtonOverlay after a double-tap-to-wake exit.
                mButtonRegistered =
                    pl::modmenu::ButtonBuilder(kBlackoutButtonId, "AMOLED Blackout")
                        .moduleId(kBlackoutModuleId)
                        .modId(modId)
                        .label("OLED")
                        .behavior(pl::modmenu::ButtonBehavior::Click)
                        .defaultVisible(true)
                        .stylePreset(pl::modmenu::ButtonStylePreset::Accent)
                        .styleColors(0xCC14181Du, 0xFF000000u, 0x994AE0A0u)
                        .textColor(0xFFFFFFFFu)
                        .activeTextColor(0xFF4AE0A0u)
                        .onEvent([](std::string_view, pl::modmenu::ButtonEvent event,
                                    float value) noexcept {
                            try {
                                auto& controls = HostControls::instance();
                                if (!controls.mInputActive.load(std::memory_order_acquire)) {
                                    return;
                                }
                                auto& hooks = GraphicsHooks::instance();
                                bool nextState = false;
                                if (event == pl::modmenu::ButtonEvent::Click) {
                                    nextState = !hooks.isHeadlessBypassEngaged();
                                } else if (event == pl::modmenu::ButtonEvent::StateChanged) {
                                    nextState = (value >= 0.5f);
                                } else {
                                    return;
                                }
                                hooks.setManualBlackout(nextState);
                                {
                                    std::lock_guard<std::mutex> detLock(controls.mDetectorMutex);
                                    controls.mDoubleTapDetector.reset();
                                }
                                logInfoSafe(
                                    nextState
                                        ? "HostControls: floating button engaged AMOLED blackout"
                                        : "HostControls: floating button disabled AMOLED blackout");
                            } catch (...) {
                            }
                        })
                        .registerButton();
            }
        }

        logger.info("HostControls initialized: trigger_mode={} double_tap_to_wake={} window_ms={} "
                    "module_registered={} button_registered={}",
                    config.host.trigger_mode, config.host.double_tap_to_wake ? "true" : "false",
                    config.host.double_tap_window_ms, mModuleRegistered ? "true" : "false",
                    mButtonRegistered ? "true" : "false");
    } catch (const std::exception& ex) {
        logger.error("HostControls::initialize() exception: {}", ex.what());
    } catch (...) {
        logger.error("HostControls::initialize() unknown exception");
    }
}

void HostControls::shutdown(pl::log::Logger& logger) noexcept {
    try {
        // Flip input gate false immediately BEFORE acquiring locks or unregistering UI.
        mInputActive.store(false, std::memory_order_release);

        std::lock_guard<std::mutex> lock(mLifecycleMutex);
        {
            std::lock_guard<std::mutex> detLock(mDetectorMutex);
            mDoubleTapDetector.reset();
        }

        if (mButtonRegistered) {
            pl::modmenu::unregisterButton(kBlackoutButtonId);
            mButtonRegistered = false;
        }
        if (mModuleRegistered) {
            pl::modmenu::unregisterModule(kBlackoutModuleId);
            mModuleRegistered = false;
        }

        GraphicsHooks::instance().setManualBlackout(false);
        logger.info("HostControls shut down cleanly");
    } catch (...) {
    }
}

bool HostControls::isActive() const noexcept {
    return mInputActive.load(std::memory_order_acquire);
}

} // namespace bo
