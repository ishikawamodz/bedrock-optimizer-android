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

struct SafeModeConfig {
    int max_boot_strikes = 2;
    int boot_grace_seconds = 10;
    bool force_safe_mode = false;

    bool operator==(const SafeModeConfig&) const = default;
};

struct DiagnosticsConfig {
    bool log_graphics_probe = true;
    bool log_mod_conflicts = true;
    bool dump_probe_report = true;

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
    DiagnosticsConfig diagnostics{};
    CoexistenceConfig coexistence{};

    bool operator==(const OptimizerConfig&) const = default;
};

static_assert(std::is_aggregate_v<SafeModeConfig>, "SafeModeConfig must remain an aggregate");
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

[[nodiscard]] std::vector<std::string> validateAndNormalize(OptimizerConfig& config);

[[nodiscard]] std::string serializeConfigJson(const OptimizerConfig& config, int indent = 2);

[[nodiscard]] ConfigParseResult parseConfigJson(std::string_view jsonText);

[[nodiscard]] std::string generateConfigSchemaJson(int indent = 2);

} // namespace bo
