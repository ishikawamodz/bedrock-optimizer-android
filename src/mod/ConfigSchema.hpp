#pragma once

#include <optional>
#include <string_view>

#include "bo/Config.hpp"

#include <pl/Config.hpp>

namespace bo::detail {

constexpr pl::config::FieldSchema makeFieldSchema(std::string_view title,
                                                  std::string_view description,
                                                  std::optional<double> minimum = std::nullopt,
                                                  std::optional<double> maximum = std::nullopt,
                                                  bool readOnly = false) noexcept {
    return pl::config::FieldSchema{
        .title = title,
        .description = description,
        .minimum = minimum,
        .maximum = maximum,
        .readOnly = readOnly,
    };
}

} // namespace bo::detail

template <> struct pl::config::Schema<bo::SafeModeConfig> {
    static constexpr std::string_view title = "Safe Mode";
    static constexpr std::string_view description =
        "Boot-grace crash protection that automatically disables runtime work after repeated early crashes.";

    static constexpr FieldSchema field(std::string_view name) {
        if (name == "max_boot_strikes") {
            return bo::detail::makeFieldSchema(
                "Max Boot Strikes",
                "Consecutive early boot failures before Safe Mode activates.",
                static_cast<double>(bo::kMinBootStrikes),
                static_cast<double>(bo::kMaxBootStrikes));
        }
        if (name == "boot_grace_seconds") {
            return bo::detail::makeFieldSchema(
                "Boot Grace Seconds",
                "Seconds of stable startup after which boot strikes reset to zero.",
                static_cast<double>(bo::kMinBootGraceSeconds),
                static_cast<double>(bo::kMaxBootGraceSeconds));
        }
        if (name == "force_safe_mode") {
            return bo::detail::makeFieldSchema(
                "Force Safe Mode",
                "Keep the mod in hook-free Safe Mode on every launch.");
        }
        if (name == "reset_strikes_now") {
            return bo::detail::makeFieldSchema(
                "Reset Boot Strikes Now",
                "One-shot non-root trigger that clears Safe Mode boot strikes on next launch and resets itself to false.");
        }
        return {};
    }
};

template <> struct pl::config::Schema<bo::ClientConfig> {
    static constexpr std::string_view title = "Client Pacing";
    static constexpr std::string_view description =
        "Frame pacing settings active in client/auto profile.";

    static constexpr FieldSchema field(std::string_view name) {
        if (name == "target_fps") {
            return bo::detail::makeFieldSchema(
                "Target FPS",
                "Client frame cap in FPS (0 = uncapped; non-zero clamped to 20-120).",
                0.0,
                static_cast<double>(bo::kMaxClientTargetFps));
        }
        if (name == "precise_pacing") {
            return bo::detail::makeFieldSchema(
                "Precise Pacing",
                "Use a short sub-millisecond spin finish for tighter frametime stability when Target FPS is active.");
        }
        return {};
    }
};

template <> struct pl::config::Schema<bo::HostConfig> {
    static constexpr std::string_view title = "Host Headless Mode";
    static constexpr std::string_view description =
        "ANR-safe headless GPU draw bypass and AMOLED blackout settings active only when profile is host.";

    static constexpr FieldSchema field(std::string_view name) {
        if (name == "headless_render_bypass") {
            return bo::detail::makeFieldSchema(
                "Headless Render Bypass",
                "Skip Minecraft draw calls on the game render thread in host profile while keeping presents and ANR heartbeats alive.");
        }
        if (name == "blackout_clear") {
            return bo::detail::makeFieldSchema(
                "AMOLED Blackout Clear",
                "Clear color buffer to pure #000000 black when bypassing draw calls in host profile (active only when render_every_n_frames is 0; disabled in preview mode to prevent strobing).");
        }
        if (name == "max_present_fps") {
            return bo::detail::makeFieldSchema(
                "Max Present FPS",
                "ANR-safe present cadence in host headless mode (clamped 4-30 FPS).",
                static_cast<double>(bo::kMinHostMaxPresentFps),
                static_cast<double>(bo::kMaxHostMaxPresentFps));
        }
        if (name == "render_every_n_frames") {
            return bo::detail::makeFieldSchema(
                "Render Every N Frames",
                "Render 1 live preview frame every N presents for scrcpy inspection without blackout strobing (0 = pure blackout).",
                static_cast<double>(bo::kMinHostRenderEveryN),
                static_cast<double>(bo::kMaxHostRenderEveryN));
        }
        if (name == "headless_delay_seconds") {
            return bo::detail::makeFieldSchema(
                "Headless Startup Delay (s)",
                "Seconds after first eligible game present before host headless draw bypass and #000000 blackout engage in delay trigger mode, keeping menus and world loading responsive (0-300s).",
                static_cast<double>(bo::kMinHostHeadlessDelaySeconds),
                static_cast<double>(bo::kMaxHostHeadlessDelaySeconds));
        }
        if (name == "trigger_mode") {
            return bo::detail::makeFieldSchema(
                "Blackout Trigger Mode",
                "Controls when Host AMOLED blackout engages: 'manual' keeps menus/world 100% visible until you tap the AMOLED Blackout button; 'delay' auto-engages after headless_delay_seconds.");
        }
        if (name == "double_tap_to_wake") {
            return bo::detail::makeFieldSchema(
                "Double-Tap to Wake",
                "Double-tap anywhere on screen while Host AMOLED blackout is active to instantly wake rendering and restore the menu.");
        }
        if (name == "double_tap_window_ms") {
            return bo::detail::makeFieldSchema(
                "Double-Tap Window (ms)",
                "Maximum interval in milliseconds between two taps to trigger wake from AMOLED blackout (150-1000 ms).",
                static_cast<double>(bo::kMinHostDoubleTapWindowMs),
                static_cast<double>(bo::kMaxHostDoubleTapWindowMs));
        }
        if (name == "show_blackout_button") {
            return bo::detail::makeFieldSchema(
                "Show AMOLED Blackout Button",
                "Register the LeviLauncher floating AMOLED Blackout button and ModMenu toggle when running in host profile.");
        }
        return {};
    }
};

template <> struct pl::config::Schema<bo::TelemetryConfig> {
    static constexpr std::string_view title = "Frame Telemetry";
    static constexpr std::string_view description =
        "Rolling frametime statistics, active backend reporting, and periodic snapshot export.";

    static constexpr FieldSchema field(std::string_view name) {
        if (name == "enabled") {
            return bo::detail::makeFieldSchema(
                "Telemetry Enabled",
                "Enable periodic telemetry_snapshot.json writes and logcat FPS summaries.");
        }
        if (name == "snapshot_interval_seconds") {
            return bo::detail::makeFieldSchema(
                "Snapshot Interval (s)",
                "Seconds between atomic data/telemetry_snapshot.json writes.",
                static_cast<double>(bo::kMinTelemetrySnapshotIntervalSeconds),
                static_cast<double>(bo::kMaxTelemetrySnapshotIntervalSeconds));
        }
        if (name == "log_summary_interval_seconds") {
            return bo::detail::makeFieldSchema(
                "Log Summary Interval (s)",
                "Seconds between concise telemetry summary lines in logcat.",
                static_cast<double>(bo::kMinTelemetryLogSummaryIntervalSeconds),
                static_cast<double>(bo::kMaxTelemetryLogSummaryIntervalSeconds));
        }
        return {};
    }
};

template <> struct pl::config::Schema<bo::DiagnosticsConfig> {
    static constexpr std::string_view title = "Diagnostics";
    static constexpr std::string_view description =
        "Read-only startup diagnostics for graphics backend, co-loaded mods, and ARM64 engine anchor discovery.";

    static constexpr FieldSchema field(std::string_view name) {
        if (name == "log_graphics_probe") {
            return bo::detail::makeFieldSchema(
                "Log Graphics Probe",
                "Log detected Vulkan/OpenGL ES libraries from /proc/self/maps.");
        }
        if (name == "log_mod_conflicts") {
            return bo::detail::makeFieldSchema(
                "Log Mod Conflicts",
                "Log co-loaded optimization or rendering mods detected in process maps.");
        }
        if (name == "dump_probe_report") {
            return bo::detail::makeFieldSchema(
                "Dump Probe Report",
                "Write a post-grace JSON diagnostics snapshot to data/probe_report.json.");
        }
        if (name == "dump_engine_probe") {
            return bo::detail::makeFieldSchema(
                "Dump Engine Probe",
                "Run a read-only single-pass ARM64 ADRP+ADD xref scan of libminecraftpe.so once after boot grace and write data/engine_probe.json (zero hooks, zero root).");
        }
        return {};
    }
};

template <> struct pl::config::Schema<bo::CoexistenceConfig> {
    static constexpr std::string_view title = "Coexistence";
    static constexpr std::string_view description =
        "Yield policies when companion rendering mods are loaded alongside Bedrock Optimizer.";

    static constexpr FieldSchema field(std::string_view name) {
        if (name == "yield_to_sodium_plus") {
            return bo::detail::makeFieldSchema(
                "Yield to Sodium+",
                "Yield intrusive glDraw* hooks and GL blackout clears when Sodium+ is detected, while keeping eglSwapBuffers telemetry and client frame pacing active at lowest priority.");
        }
        if (name == "yield_to_bedrock_tools") {
            return bo::detail::makeFieldSchema(
                "Yield to BedrockTools",
                "Yield intrusive glDraw* hooks and GL blackout clears when BedrockTools is detected, while keeping eglSwapBuffers telemetry and client frame pacing active at lowest priority.");
        }
        return {};
    }
};

template <> struct pl::config::Schema<bo::OptimizerConfig> {
    static constexpr std::string_view title = "Bedrock Optimizer Config";
    static constexpr std::string_view description =
        "Configuration for Bedrock Optimizer (performance-only native Android mod for LeviLauncher).";

    static constexpr FieldSchema field(std::string_view name) {
        if (name == "version") {
            return bo::detail::makeFieldSchema(
                "Config Version",
                "Internal configuration schema version.",
                std::nullopt,
                std::nullopt,
                true);
        }
        if (name == "enabled") {
            return bo::detail::makeFieldSchema(
                "Enabled",
                "Master switch to enable or disable Bedrock Optimizer.");
        }
        if (name == "profile") {
            return bo::detail::makeFieldSchema(
                "Profile",
                "Runtime profile selector: auto, client, or host.");
        }
        if (name == "safe_mode") {
            return bo::detail::makeFieldSchema(
                "Safe Mode",
                "Boot-grace crash protection that automatically disables runtime work after repeated early crashes.");
        }
        if (name == "client") {
            return bo::detail::makeFieldSchema(
                "Client Pacing",
                "Frame pacing settings active in client/auto profile.");
        }
        if (name == "host") {
            return bo::detail::makeFieldSchema(
                "Host Headless Mode",
                "ANR-safe headless GPU draw bypass and AMOLED blackout settings active only when profile is host.");
        }
        if (name == "telemetry") {
            return bo::detail::makeFieldSchema(
                "Frame Telemetry",
                "Rolling frametime statistics, active backend reporting, and periodic snapshot export.");
        }
        if (name == "diagnostics") {
            return bo::detail::makeFieldSchema(
                "Diagnostics",
                "Read-only startup diagnostics for graphics backend and co-loaded mod detection.");
        }
        if (name == "coexistence") {
            return bo::detail::makeFieldSchema(
                "Coexistence",
                "Yield policies when companion rendering mods are loaded alongside Bedrock Optimizer.");
        }
        return {};
    }
};

static_assert(pl::config::TypedConfig<bo::OptimizerConfig>,
              "bo::OptimizerConfig must satisfy pl::config::TypedConfig");
