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

void clampField(int& value, int minValue, int maxValue, const char* fieldName,
                std::vector<std::string>& warnings) {
    const int clamped = std::clamp(value, minValue, maxValue);
    if (clamped != value) {
        warnings.push_back(std::string(fieldName) + " (" + std::to_string(value) +
                           ") out of range [" + std::to_string(minValue) + ", " +
                           std::to_string(maxValue) + "]; clamped to " + std::to_string(clamped));
        value = clamped;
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
             {"reset_strikes_now", config.safe_mode.reset_strikes_now},
         }},
        {"client",
         OrderedJson{
             {"target_fps", config.client.target_fps},
             {"precise_pacing", config.client.precise_pacing},
         }},
        {"host",
         OrderedJson{
             {"headless_render_bypass", config.host.headless_render_bypass},
             {"blackout_clear", config.host.blackout_clear},
             {"max_present_fps", config.host.max_present_fps},
             {"render_every_n_frames", config.host.render_every_n_frames},
             {"headless_delay_seconds", config.host.headless_delay_seconds},
             {"trigger_mode", config.host.trigger_mode},
             {"double_tap_to_wake", config.host.double_tap_to_wake},
             {"double_tap_window_ms", config.host.double_tap_window_ms},
             {"show_blackout_button", config.host.show_blackout_button},
         }},
        {"telemetry",
         OrderedJson{
             {"enabled", config.telemetry.enabled},
             {"snapshot_interval_seconds", config.telemetry.snapshot_interval_seconds},
             {"log_summary_interval_seconds", config.telemetry.log_summary_interval_seconds},
         }},
        {"diagnostics",
         OrderedJson{
             {"log_graphics_probe", config.diagnostics.log_graphics_probe},
             {"log_mod_conflicts", config.diagnostics.log_mod_conflicts},
             {"dump_probe_report", config.diagnostics.dump_probe_report},
             {"dump_engine_probe", config.diagnostics.dump_engine_probe},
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

bool isValidHostTriggerMode(std::string_view mode) noexcept {
    return mode == "manual" || mode == "delay";
}

std::string_view resolveEffectiveProfile(std::string_view configuredProfile) noexcept {
    if (configuredProfile == "host") {
        return "host";
    }
    return "client";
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

    clampField(config.safe_mode.max_boot_strikes, kMinBootStrikes, kMaxBootStrikes,
               "safe_mode.max_boot_strikes", warnings);
    clampField(config.safe_mode.boot_grace_seconds, kMinBootGraceSeconds, kMaxBootGraceSeconds,
               "safe_mode.boot_grace_seconds", warnings);

    if (config.client.target_fps < 0) {
        warnings.push_back("client.target_fps (" + std::to_string(config.client.target_fps) +
                           ") cannot be negative; normalized to 0 (uncapped)");
        config.client.target_fps = 0;
    } else if (config.client.target_fps > 0) {
        clampField(config.client.target_fps, kMinClientTargetFps, kMaxClientTargetFps,
                   "client.target_fps", warnings);
    }

    clampField(config.host.max_present_fps, kMinHostMaxPresentFps, kMaxHostMaxPresentFps,
               "host.max_present_fps", warnings);
    clampField(config.host.render_every_n_frames, kMinHostRenderEveryN, kMaxHostRenderEveryN,
               "host.render_every_n_frames", warnings);
    clampField(config.host.headless_delay_seconds, kMinHostHeadlessDelaySeconds,
               kMaxHostHeadlessDelaySeconds, "host.headless_delay_seconds", warnings);
    if (!isValidHostTriggerMode(config.host.trigger_mode)) {
        warnings.push_back("Unknown host.trigger_mode '" + config.host.trigger_mode +
                           "'; falling back to 'manual'");
        config.host.trigger_mode = "manual";
    }
    clampField(config.host.double_tap_window_ms, kMinHostDoubleTapWindowMs,
               kMaxHostDoubleTapWindowMs, "host.double_tap_window_ms", warnings);

    clampField(config.telemetry.snapshot_interval_seconds, kMinTelemetrySnapshotIntervalSeconds,
               kMaxTelemetrySnapshotIntervalSeconds, "telemetry.snapshot_interval_seconds",
               warnings);
    clampField(config.telemetry.log_summary_interval_seconds,
               kMinTelemetryLogSummaryIntervalSeconds, kMaxTelemetryLogSummaryIntervalSeconds,
               "telemetry.log_summary_interval_seconds", warnings);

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
                readIfMatches(sm, "reset_strikes_now",
                              result.config.safe_mode.reset_strikes_now, result.warnings);
            } else {
                result.warnings.emplace_back(
                    "Field 'safe_mode' is not a JSON object; keeping defaults");
            }
        }

        if (parsed.contains("client")) {
            if (parsed.at("client").is_object()) {
                const auto& cli = parsed.at("client");
                readIfMatches(cli, "target_fps", result.config.client.target_fps, result.warnings);
                readIfMatches(cli, "precise_pacing", result.config.client.precise_pacing,
                              result.warnings);
            } else {
                result.warnings.emplace_back(
                    "Field 'client' is not a JSON object; keeping defaults");
            }
        }

        if (parsed.contains("host")) {
            if (parsed.at("host").is_object()) {
                const auto& host = parsed.at("host");
                readIfMatches(host, "headless_render_bypass",
                              result.config.host.headless_render_bypass, result.warnings);
                readIfMatches(host, "blackout_clear", result.config.host.blackout_clear,
                              result.warnings);
                readIfMatches(host, "max_present_fps", result.config.host.max_present_fps,
                              result.warnings);
                readIfMatches(host, "render_every_n_frames",
                              result.config.host.render_every_n_frames, result.warnings);
                readIfMatches(host, "headless_delay_seconds",
                              result.config.host.headless_delay_seconds, result.warnings);
                readIfMatches(host, "trigger_mode", result.config.host.trigger_mode,
                              result.warnings);
                readIfMatches(host, "double_tap_to_wake", result.config.host.double_tap_to_wake,
                              result.warnings);
                readIfMatches(host, "double_tap_window_ms",
                              result.config.host.double_tap_window_ms, result.warnings);
                readIfMatches(host, "show_blackout_button",
                              result.config.host.show_blackout_button, result.warnings);
            } else {
                result.warnings.emplace_back(
                    "Field 'host' is not a JSON object; keeping defaults");
            }
        }

        if (parsed.contains("telemetry")) {
            if (parsed.at("telemetry").is_object()) {
                const auto& tel = parsed.at("telemetry");
                readIfMatches(tel, "enabled", result.config.telemetry.enabled, result.warnings);
                readIfMatches(tel, "snapshot_interval_seconds",
                              result.config.telemetry.snapshot_interval_seconds, result.warnings);
                readIfMatches(tel, "log_summary_interval_seconds",
                              result.config.telemetry.log_summary_interval_seconds,
                              result.warnings);
            } else {
                result.warnings.emplace_back(
                    "Field 'telemetry' is not a JSON object; keeping defaults");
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
                readIfMatches(diag, "dump_engine_probe",
                              result.config.diagnostics.dump_engine_probe, result.warnings);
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
                       {"reset_strikes_now", defaults.safe_mode.reset_strikes_now},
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
                             "Keep the mod in hook-free Safe Mode on every launch."},
                        }},
                       {"reset_strikes_now",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.safe_mode.reset_strikes_now},
                            {"title", "Reset Boot Strikes Now"},
                            {"description",
                             "One-shot non-root trigger that clears Safe Mode boot strikes on next launch and resets itself to false."},
                        }},
                   }},
              }},
             {"client",
              OrderedJson{
                  {"type", "object"},
                  {"title", "Client Pacing"},
                  {"description",
                   "Frame pacing settings active in client/auto profile."},
                  {"default",
                   OrderedJson{
                       {"target_fps", defaults.client.target_fps},
                       {"precise_pacing", defaults.client.precise_pacing},
                   }},
                  {"properties",
                   OrderedJson{
                       {"target_fps",
                        OrderedJson{
                            {"type", "integer"},
                            {"default", defaults.client.target_fps},
                            {"title", "Target FPS"},
                            {"description",
                             "Client frame cap in FPS (0 = uncapped; non-zero clamped to 20-120)."},
                            {"minimum", 0},
                            {"maximum", kMaxClientTargetFps},
                        }},
                       {"precise_pacing",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.client.precise_pacing},
                            {"title", "Precise Pacing"},
                            {"description",
                             "Use a short sub-millisecond spin finish for tighter frametime stability when Target FPS is active."},
                        }},
                   }},
              }},
             {"host",
              OrderedJson{
                  {"type", "object"},
                  {"title", "Host Headless Mode"},
                  {"description",
                   "ANR-safe headless GPU draw bypass and AMOLED blackout settings active only when profile is host."},
                  {"default",
                   OrderedJson{
                       {"headless_render_bypass", defaults.host.headless_render_bypass},
                       {"blackout_clear", defaults.host.blackout_clear},
                       {"max_present_fps", defaults.host.max_present_fps},
                       {"render_every_n_frames", defaults.host.render_every_n_frames},
                       {"headless_delay_seconds", defaults.host.headless_delay_seconds},
                       {"trigger_mode", defaults.host.trigger_mode},
                       {"double_tap_to_wake", defaults.host.double_tap_to_wake},
                       {"double_tap_window_ms", defaults.host.double_tap_window_ms},
                       {"show_blackout_button", defaults.host.show_blackout_button},
                   }},
                  {"properties",
                   OrderedJson{
                       {"headless_render_bypass",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.host.headless_render_bypass},
                            {"title", "Headless Render Bypass"},
                            {"description",
                             "Skip Minecraft draw calls on the game render thread in host profile while keeping presents and ANR heartbeats alive."},
                        }},
                       {"blackout_clear",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.host.blackout_clear},
                            {"title", "AMOLED Blackout Clear"},
                            {"description",
                             "Clear color buffer to pure #000000 black when bypassing draw calls in host profile (active only when render_every_n_frames is 0; disabled in preview mode to prevent strobing)."},
                        }},
                       {"max_present_fps",
                        OrderedJson{
                            {"type", "integer"},
                            {"default", defaults.host.max_present_fps},
                            {"title", "Max Present FPS"},
                            {"description",
                             "ANR-safe present cadence in host headless mode (clamped 4-30 FPS)."},
                            {"minimum", kMinHostMaxPresentFps},
                            {"maximum", kMaxHostMaxPresentFps},
                        }},
                       {"render_every_n_frames",
                        OrderedJson{
                            {"type", "integer"},
                            {"default", defaults.host.render_every_n_frames},
                            {"title", "Render Every N Frames"},
                            {"description",
                             "Render 1 live preview frame every N presents for scrcpy inspection without blackout strobing (0 = pure blackout)."},
                            {"minimum", kMinHostRenderEveryN},
                            {"maximum", kMaxHostRenderEveryN},
                        }},
                       {"headless_delay_seconds",
                        OrderedJson{
                            {"type", "integer"},
                            {"default", defaults.host.headless_delay_seconds},
                            {"title", "Headless Startup Delay (s)"},
                            {"description",
                             "Seconds after first eligible game present before host headless draw bypass and #000000 blackout engage in delay trigger mode, keeping menus and world loading responsive (0-300s)."},
                            {"minimum", kMinHostHeadlessDelaySeconds},
                            {"maximum", kMaxHostHeadlessDelaySeconds},
                        }},
                       {"trigger_mode",
                        OrderedJson{
                            {"type", "string"},
                            {"enum", OrderedJson::array({"manual", "delay"})},
                            {"default", defaults.host.trigger_mode},
                            {"title", "Blackout Trigger Mode"},
                            {"description",
                             "Controls when Host AMOLED blackout engages: 'manual' keeps menus/world 100% visible until you tap the AMOLED Blackout button; 'delay' auto-engages after headless_delay_seconds."},
                        }},
                       {"double_tap_to_wake",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.host.double_tap_to_wake},
                            {"title", "Double-Tap to Wake"},
                            {"description",
                             "Double-tap anywhere on screen while Host AMOLED blackout is active to instantly wake rendering and restore the menu."},
                        }},
                       {"double_tap_window_ms",
                        OrderedJson{
                            {"type", "integer"},
                            {"default", defaults.host.double_tap_window_ms},
                            {"title", "Double-Tap Window (ms)"},
                            {"description",
                             "Maximum interval in milliseconds between two taps to trigger wake from AMOLED blackout (150-1000 ms)."},
                            {"minimum", kMinHostDoubleTapWindowMs},
                            {"maximum", kMaxHostDoubleTapWindowMs},
                        }},
                       {"show_blackout_button",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.host.show_blackout_button},
                            {"title", "Show AMOLED Blackout Button"},
                            {"description",
                             "Register the LeviLauncher floating AMOLED Blackout button and ModMenu toggle when running in host profile."},
                        }},
                   }},
              }},
             {"telemetry",
              OrderedJson{
                  {"type", "object"},
                  {"title", "Frame Telemetry"},
                  {"description",
                   "Rolling frametime statistics, active backend reporting, and periodic snapshot export."},
                  {"default",
                   OrderedJson{
                       {"enabled", defaults.telemetry.enabled},
                       {"snapshot_interval_seconds", defaults.telemetry.snapshot_interval_seconds},
                       {"log_summary_interval_seconds",
                        defaults.telemetry.log_summary_interval_seconds},
                   }},
                  {"properties",
                   OrderedJson{
                       {"enabled",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.telemetry.enabled},
                            {"title", "Telemetry Enabled"},
                            {"description",
                             "Enable periodic telemetry_snapshot.json writes and logcat FPS summaries."},
                        }},
                       {"snapshot_interval_seconds",
                        OrderedJson{
                            {"type", "integer"},
                            {"default", defaults.telemetry.snapshot_interval_seconds},
                            {"title", "Snapshot Interval (s)"},
                            {"description",
                             "Seconds between atomic data/telemetry_snapshot.json writes."},
                            {"minimum", kMinTelemetrySnapshotIntervalSeconds},
                            {"maximum", kMaxTelemetrySnapshotIntervalSeconds},
                        }},
                       {"log_summary_interval_seconds",
                        OrderedJson{
                            {"type", "integer"},
                            {"default", defaults.telemetry.log_summary_interval_seconds},
                            {"title", "Log Summary Interval (s)"},
                            {"description",
                             "Seconds between concise telemetry summary lines in logcat."},
                            {"minimum", kMinTelemetryLogSummaryIntervalSeconds},
                            {"maximum", kMaxTelemetryLogSummaryIntervalSeconds},
                        }},
                   }},
              }},
             {"diagnostics",
              OrderedJson{
                  {"type", "object"},
                  {"title", "Diagnostics"},
                  {"description",
                   "Read-only startup diagnostics for graphics backend, co-loaded mods, and ARM64 engine anchor discovery."},
                  {"default",
                   OrderedJson{
                       {"log_graphics_probe", defaults.diagnostics.log_graphics_probe},
                       {"log_mod_conflicts", defaults.diagnostics.log_mod_conflicts},
                       {"dump_probe_report", defaults.diagnostics.dump_probe_report},
                       {"dump_engine_probe", defaults.diagnostics.dump_engine_probe},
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
                       {"dump_engine_probe",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.diagnostics.dump_engine_probe},
                            {"title", "Dump Engine Probe"},
                            {"description",
                             "Run a read-only single-pass ARM64 ADRP+ADD xref scan of libminecraftpe.so once after boot grace and write data/engine_probe.json (zero hooks, zero root)."},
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
                             "Yield intrusive glDraw* hooks and GL blackout clears when Sodium+ is detected, while keeping eglSwapBuffers telemetry and client frame pacing active at lowest priority."},
                        }},
                       {"yield_to_bedrock_tools",
                        OrderedJson{
                            {"type", "boolean"},
                            {"default", defaults.coexistence.yield_to_bedrock_tools},
                            {"title", "Yield to BedrockTools"},
                            {"description",
                             "Yield intrusive glDraw* hooks and GL blackout clears when BedrockTools is detected, while keeping eglSwapBuffers telemetry and client frame pacing active at lowest priority."},
                        }},
                   }},
              }},
         }},
    };
    return schema.dump(indent) + "\n";
}

} // namespace bo
