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
                "Keep the mod in diagnostic-free Safe Mode on every launch.");
        }
        return {};
    }
};

template <> struct pl::config::Schema<bo::DiagnosticsConfig> {
    static constexpr std::string_view title = "Diagnostics";
    static constexpr std::string_view description =
        "Read-only startup diagnostics for graphics backend and co-loaded mod detection.";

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
                "Yield future OpenGL ES graphics hooks when Sodium+ is detected.");
        }
        if (name == "yield_to_bedrock_tools") {
            return bo::detail::makeFieldSchema(
                "Yield to BedrockTools",
                "Yield future OpenGL ES graphics hooks when BedrockTools is detected.");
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
