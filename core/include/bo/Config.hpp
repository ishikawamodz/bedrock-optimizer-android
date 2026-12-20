#pragma once

#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "bo/Version.hpp"

namespace bo {

inline constexpr int kMinBootStrikes = 1;
inline constexpr int kMaxBootStrikes = 10;
inline constexpr int kMinBootGraceSeconds = 3;
inline constexpr int kMaxBootGraceSeconds = 60;

inline constexpr int kMinClientTargetFps = 20;
inline constexpr int kMaxClientTargetFps = 120;

inline constexpr int kMinHostMaxPresentFps = 4;
inline constexpr int kMaxHostMaxPresentFps = 30;
inline constexpr int kMinHostRenderEveryN = 0;
inline constexpr int kMaxHostRenderEveryN = 120;
inline constexpr int kMinHostHeadlessDelaySeconds = 0;
inline constexpr int kMaxHostHeadlessDelaySeconds = 300;
inline constexpr int kMinHostDoubleTapWindowMs = 150;
inline constexpr int kMaxHostDoubleTapWindowMs = 1000;

inline constexpr int kMinTelemetrySnapshotIntervalSeconds = 1;
inline constexpr int kMaxTelemetrySnapshotIntervalSeconds = 60;
inline constexpr int kMinTelemetryLogSummaryIntervalSeconds = 5;
inline constexpr int kMaxTelemetryLogSummaryIntervalSeconds = 300;

struct SafeModeConfig {
    int max_boot_strikes = 2;
    int boot_grace_seconds = 10;
    bool force_safe_mode = false;
    bool reset_strikes_now = false;

    bool operator==(const SafeModeConfig&) const = default;
};

struct ClientConfig {
    int target_fps = 0;
    bool precise_pacing = true;

    bool operator==(const ClientConfig&) const = default;
};

struct HostConfig {
    bool headless_render_bypass = true;
    bool blackout_clear = true;
    int max_present_fps = 10;
    int render_every_n_frames = 0;
    int headless_delay_seconds = 30;
    std::string trigger_mode = "manual";
    bool double_tap_to_wake = true;
    int double_tap_window_ms = 400;
    bool show_blackout_button = true;

    bool operator==(const HostConfig&) const = default;
};

struct TelemetryConfig {
    bool enabled = true;
    int snapshot_interval_seconds = 5;
    int log_summary_interval_seconds = 15;

    bool operator==(const TelemetryConfig&) const = default;
};

struct DiagnosticsConfig {
    bool log_graphics_probe = true;
    bool log_mod_conflicts = true;
    bool dump_probe_report = true;
    bool dump_engine_probe = true;

    bool operator==(const DiagnosticsConfig&) const = default;
};

struct CoexistenceConfig {
    bool yield_to_sodium_plus = true;
    bool yield_to_bedrock_tools = true;

    bool operator==(const CoexistenceConfig&) const = default;
};

// Aggregate layout with integral `version` member satisfies upstream
// pl::config::TypedConfig without introducing any preloader dependency in core.
struct OptimizerConfig {
    int version = kConfigSchemaVersion;
    bool enabled = true;
    std::string profile = "client";
    SafeModeConfig safe_mode{};
    ClientConfig client{};
    HostConfig host{};
    TelemetryConfig telemetry{};
    DiagnosticsConfig diagnostics{};
    CoexistenceConfig coexistence{};

    bool operator==(const OptimizerConfig&) const = default;
};

static_assert(std::is_aggregate_v<SafeModeConfig>, "SafeModeConfig must remain an aggregate");
static_assert(std::is_aggregate_v<ClientConfig>, "ClientConfig must remain an aggregate");
static_assert(std::is_aggregate_v<HostConfig>, "HostConfig must remain an aggregate");
static_assert(std::is_aggregate_v<TelemetryConfig>, "TelemetryConfig must remain an aggregate");
static_assert(std::is_aggregate_v<DiagnosticsConfig>, "DiagnosticsConfig must remain an aggregate");
static_assert(std::is_aggregate_v<CoexistenceConfig>, "CoexistenceConfig must remain an aggregate");
static_assert(std::is_aggregate_v<OptimizerConfig>, "OptimizerConfig must remain an aggregate");

struct ConfigParseResult {
    OptimizerConfig config{};
    bool ok = false;
    std::vector<std::string> warnings{};
    std::string error{};
};

[[nodiscard]] bool isValidProfile(std::string_view profile) noexcept;

[[nodiscard]] bool isValidHostTriggerMode(std::string_view mode) noexcept;

[[nodiscard]] std::string_view resolveEffectiveProfile(std::string_view configuredProfile) noexcept;

[[nodiscard]] std::vector<std::string> validateAndNormalize(OptimizerConfig& config);

[[nodiscard]] std::string serializeConfigJson(const OptimizerConfig& config, int indent = 2);

[[nodiscard]] ConfigParseResult parseConfigJson(std::string_view jsonText);

[[nodiscard]] std::string generateConfigSchemaJson(int indent = 2);

} // namespace bo
