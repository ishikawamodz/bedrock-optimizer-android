#include "bo/Config.hpp"

#include <algorithm>
#include <exception>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

namespace bo {

namespace {

using OrderedJson = nlohmann::ordered_json;

template <typename T>
void readIfMatches(const nlohmann::json& obj, const char* key, T& target,
                   std::vector<std::string>& warnings) {
    if (!obj.is_object() || !obj.contains(key)) {
        return;
    }
    const auto& value = obj.at(key);
    if constexpr (std::is_same_v<T, bool>) {
        if (value.is_boolean()) {
            target = value.get<bool>();
        } else {
            warnings.emplace_back(std::string("Field '") + key +
                                  "' has invalid type (expected boolean); keeping default");
        }
    } else if constexpr (std::is_same_v<T, int>) {
        if (value.is_number_integer()) {
            target = value.get<int>();
        } else {
            warnings.emplace_back(std::string("Field '") + key +
                                  "' has invalid type (expected integer); keeping default");
        }
    } else if constexpr (std::is_same_v<T, std::string>) {
        if (value.is_string()) {
            target = value.get<std::string>();
        } else {
            warnings.emplace_back(std::string("Field '") + key +
                                  "' has invalid type (expected string); keeping default");
        }
    }
}

OrderedJson toOrderedJson(const OptimizerConfig& config) {
    return OrderedJson{
        {"version", config.version},
        {"enabled", config.enabled},
        {"profile", config.profile},
        {"safe_mode",
         OrderedJson{
             {"max_boot_strikes", config.safe_mode.max_boot_strikes},
             {"boot_grace_seconds", config.safe_mode.boot_grace_seconds},
             {"force_safe_mode", config.safe_mode.force_safe_mode},
         }},
        {"diagnostics",
         OrderedJson{
             {"log_graphics_probe", config.diagnostics.log_graphics_probe},
             {"log_mod_conflicts", config.diagnostics.log_mod_conflicts},
             {"dump_probe_report", config.diagnostics.dump_probe_report},
         }},
        {"coexistence",
         OrderedJson{
             {"yield_to_sodium_plus", config.coexistence.yield_to_sodium_plus},
             {"yield_to_bedrock_tools", config.coexistence.yield_to_bedrock_tools},
         }},
    };
}

} // namespace

bool isValidProfile(std::string_view profile) noexcept {
    return profile == "auto" || profile == "client" || profile == "host";
}

std::vector<std::string> validateAndNormalize(OptimizerConfig& config) {
    std::vector<std::string> warnings;

    if (config.version != kConfigSchemaVersion) {
        warnings.push_back("Config version " + std::to_string(config.version) +
                           " does not match expected schema version " +
                           std::to_string(kConfigSchemaVersion) + "; normalized to " +
                           std::to_string(kConfigSchemaVersion));
        config.version = kConfigSchemaVersion;
    }

    if (!isValidProfile(config.profile)) {
        warnings.push_back("Unknown profile '" + config.profile +
                           "'; falling back to 'client'");
        config.profile = "client";
    }

    const int clampedStrikes = std::clamp(config.safe_mode.max_boot_strikes,
                                          kMinBootStrikes, kMaxBootStrikes);
    if (clampedStrikes != config.safe_mode.max_boot_strikes) {
        warnings.push_back("safe_mode.max_boot_strikes (" +
                           std::to_string(config.safe_mode.max_boot_strikes) +
                           ") out of range [" + std::to_string(kMinBootStrikes) + ", " +
                           std::to_string(kMaxBootStrikes) + "]; clamped to " +
                           std::to_string(clampedStrikes));
        config.safe_mode.max_boot_strikes = clampedStrikes;
    }

    const int clampedGrace = std::clamp(config.safe_mode.boot_grace_seconds,
                                        kMinBootGraceSeconds, kMaxBootGraceSeconds);
    if (clampedGrace != config.safe_mode.boot_grace_seconds) {
        warnings.push_back("safe_mode.boot_grace_seconds (" +
                           std::to_string(config.safe_mode.boot_grace_seconds) +
                           ") out of range [" + std::to_string(kMinBootGraceSeconds) + ", " +
                           std::to_string(kMaxBootGraceSeconds) + "]; clamped to " +
                           std::to_string(clampedGrace));
        config.safe_mode.boot_grace_seconds = clampedGrace;
    }

    return warnings;
}

std::string serializeConfigJson(const OptimizerConfig& config, int indent) {
    return toOrderedJson(config).dump(indent) + "\n";
}

ConfigParseResult parseConfigJson(std::string_view jsonText) {
    ConfigParseResult result;
    result.config = OptimizerConfig{};

    try {
        const auto parsed = nlohmann::json::parse(jsonText);
        if (!parsed.is_object()) {
            result.error = "Config root must be a JSON object";
            return result;
        }

        if (parsed.contains("version")) {
            readIfMatches(parsed, "version", result.config.version, result.warnings);
        } else if (parsed.contains("schema_version")) {
            readIfMatches(parsed, "schema_version", result.config.version, result.warnings);
            result.warnings.emplace_back(
                "Legacy key 'schema_version' mapped to 'version'");
        }

        readIfMatches(parsed, "enabled", result.config.enabled, result.warnings);
        readIfMatches(parsed, "profile", result.config.profile, result.warnings);

        if (parsed.contains("safe_mode")) {
            if (parsed.at("safe_mode").is_object()) {
                const auto& sm = parsed.at("safe_mode");
                readIfMatches(sm, "max_boot_strikes",
                              result.config.safe_mode.max_boot_strikes, result.warnings);
                readIfMatches(sm, "boot_grace_seconds",
                              result.config.safe_mode.boot_grace_seconds, result.warnings);
                readIfMatches(sm, "force_safe_mode",
                              result.config.safe_mode.force_safe_mode, result.warnings);
            } else {
                result.warnings.emplace_back(
                    "Field 'safe_mode' is not a JSON object; keeping defaults");
            }
        }

        if (parsed.contains("diagnostics")) {
            if (parsed.at("diagnostics").is_object()) {
                const auto& diag = parsed.at("diagnostics");
                readIfMatches(diag, "log_graphics_probe",
                              result.config.diagnostics.log_graphics_probe, result.warnings);
                readIfMatches(diag, "log_mod_conflicts",
                              result.config.diagnostics.log_mod_conflicts, result.warnings);
                readIfMatches(diag, "dump_probe_report",
                              result.config.diagnostics.dump_probe_report, result.warnings);
            } else {
                result.warnings.emplace_back(
                    "Field 'diagnostics' is not a JSON object; keeping defaults");
            }
        }

        if (parsed.contains("coexistence")) {
            if (parsed.at("coexistence").is_object()) {
                const auto& coex = parsed.at("coexistence");
                readIfMatches(coex, "yield_to_sodium_plus",
                              result.config.coexistence.yield_to_sodium_plus, result.warnings);
                readIfMatches(coex, "yield_to_bedrock_tools",
                              result.config.coexistence.yield_to_bedrock_tools, result.warnings);
            } else {
                result.warnings.emplace_back(
                    "Field 'coexistence' is not a JSON object; keeping defaults");
            }
        }

        auto normWarnings = validateAndNormalize(result.config);
        result.warnings.insert(result.warnings.end(),
                               std::make_move_iterator(normWarnings.begin()),
                               std::make_move_iterator(normWarnings.end()));
        result.ok = true;
    } catch (const std::exception& ex) {
        result.ok = false;
        result.error = ex.what();
    }

    return result;
}

std::string generateConfigSchemaJson(int indent) {
    const OptimizerConfig defaults{};
    const OrderedJson schema{
        {"type", "object"},
        {"title", "Bedrock Optimizer Config"},
        {"description",
         "Configuration for Bedrock Optimizer (performance-only native Android mod for LeviLauncher)."},
        {"properties",
         OrderedJson{
             {"version",
              OrderedJson{
                  {"type", "integer"},
                  {"default", defaults.version},
                  {"title", "Config Version"},
                  {"description", "Internal configuration schema version."},
                  {"readOnly", true},
              }},
             {"enabled",
              OrderedJson{
                  {"type", "boolean"},
                  {"default", defaults.enabled},
                  {"title", "Enabled"},
                  {"description", "Master switch to enable or disable Bedrock Optimizer."},
              }},
             {"profile",
              OrderedJson{
                  {"type", "string"},
                  {"enum", OrderedJson::array({"auto", "client", "host"})},
                  {"default", defaults.profile},
                  {"title", "Profile"},
                  {"description", "Runtime profile selector: auto, client, or host."},
              }},
             {"safe_mode",
              OrderedJson{
                  {"type", "object"},
                  {"title", "Safe Mode"},
                  {"description",
                   "Boot-grace crash protection that automatically disables runtime work after repeated early crashes."},
                  {"default",
                   OrderedJson{
                       {"max_boot_strikes", defaults.safe_mode.max_boot_strikes},
                       {"boot_grace_seconds", defaults.safe_mode.boot_grace_seconds},
                       {"force_safe_mode", defaults.safe_mode.force_safe_mode},
                   }},
                  {"properties",
                   OrderedJson{
                       {"max_boot_strikes",
                        OrderedJson{
                            {"type", "integer"},
                            {"default", defaults.safe_mode.max_boot_strikes},
                            {"title", "Max Boot Strikes"},
                            {"description",
                             "Consecutive early boot failures before Safe Mode activates."},
                            {"minimum", kMinBootStrikes},
                            {"maximum", kMaxBootStrikes},
                        }},
                       {"boot_grace_seconds",
                        OrderedJson{
                            {"type", "integer"},
                            {"default", defaults.safe_mode.boot_grace_seconds},
                            {"title", "Boot Grace Seconds"},
                            {"description",
                             "Seconds of stable startup after which boot strikes reset to zero."},
                            {"minimum", kMinBootGraceSeconds},
                            {"maximum", kMaxBootGraceSeconds},
                        }},
                       {"force_safe_mode",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.safe_mode.force_safe_mode},
                            {"title", "Force Safe Mode"},
                            {"description",
                             "Keep the mod in diagnostic-free Safe Mode on every launch."},
                        }},
                   }},
              }},
             {"diagnostics",
              OrderedJson{
                  {"type", "object"},
                  {"title", "Diagnostics"},
                  {"description",
                   "Read-only startup diagnostics for graphics backend and co-loaded mod detection."},
                  {"default",
                   OrderedJson{
                       {"log_graphics_probe", defaults.diagnostics.log_graphics_probe},
                       {"log_mod_conflicts", defaults.diagnostics.log_mod_conflicts},
                       {"dump_probe_report", defaults.diagnostics.dump_probe_report},
                   }},
                  {"properties",
                   OrderedJson{
                       {"log_graphics_probe",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.diagnostics.log_graphics_probe},
                            {"title", "Log Graphics Probe"},
                            {"description",
                             "Log detected Vulkan/OpenGL ES libraries from /proc/self/maps."},
                        }},
                       {"log_mod_conflicts",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.diagnostics.log_mod_conflicts},
                            {"title", "Log Mod Conflicts"},
                            {"description",
                             "Log co-loaded optimization or rendering mods detected in process maps."},
                        }},
                       {"dump_probe_report",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.diagnostics.dump_probe_report},
                            {"title", "Dump Probe Report"},
                            {"description",
                             "Write a post-grace JSON diagnostics snapshot to data/probe_report.json."},
                        }},
                   }},
              }},
             {"coexistence",
              OrderedJson{
                  {"type", "object"},
                  {"title", "Coexistence"},
                  {"description",
                   "Yield policies when companion rendering mods are loaded alongside Bedrock Optimizer."},
                  {"default",
                   OrderedJson{
                       {"yield_to_sodium_plus", defaults.coexistence.yield_to_sodium_plus},
                       {"yield_to_bedrock_tools", defaults.coexistence.yield_to_bedrock_tools},
                   }},
                  {"properties",
                   OrderedJson{
                       {"yield_to_sodium_plus",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.coexistence.yield_to_sodium_plus},
                            {"title", "Yield to Sodium+"},
                            {"description",
                             "Yield future OpenGL ES graphics hooks when Sodium+ is detected."},
                        }},
                       {"yield_to_bedrock_tools",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.coexistence.yield_to_bedrock_tools},
                            {"title", "Yield to BedrockTools"},
                            {"description",
                             "Yield future OpenGL ES graphics hooks when BedrockTools is detected."},
                        }},
                   }},
              }},
         }},
    };
    return schema.dump(indent) + "\n";
}

} // namespace bo
