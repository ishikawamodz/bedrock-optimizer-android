#include "bo/Config.hpp"
#include "bo/Version.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

#include <nlohmann/json.hpp>

namespace {

int gFailures = 0;

void expect(bool condition, const char* expr, int line) {
    if (!condition) {
        std::cerr << "FAIL [test_config.cpp:" << line << "]: " << expr << '\n';
        ++gFailures;
    }
}

#define BO_EXPECT(expr) expect((expr), #expr, __LINE__)

void testDefaults() {
    const bo::OptimizerConfig cfg{};
    BO_EXPECT(cfg.version == bo::kConfigSchemaVersion);
    BO_EXPECT(cfg.version == 4);
    BO_EXPECT(cfg.enabled == true);
    BO_EXPECT(cfg.profile == "client");

    BO_EXPECT(cfg.safe_mode.max_boot_strikes == 2);
    BO_EXPECT(cfg.safe_mode.boot_grace_seconds == 10);
    BO_EXPECT(cfg.safe_mode.force_safe_mode == false);
    BO_EXPECT(cfg.safe_mode.reset_strikes_now == false);

    BO_EXPECT(cfg.client.target_fps == 0);
    BO_EXPECT(cfg.client.precise_pacing == true);

    BO_EXPECT(cfg.host.headless_render_bypass == true);
    BO_EXPECT(cfg.host.blackout_clear == true);
    BO_EXPECT(cfg.host.max_present_fps == 10);
    BO_EXPECT(cfg.host.render_every_n_frames == 0);
    BO_EXPECT(cfg.host.headless_delay_seconds == 30);
    BO_EXPECT(cfg.host.trigger_mode == "manual");
    BO_EXPECT(cfg.host.double_tap_to_wake == true);
    BO_EXPECT(cfg.host.double_tap_window_ms == 400);
    BO_EXPECT(cfg.host.show_blackout_button == true);

    BO_EXPECT(cfg.telemetry.enabled == true);
    BO_EXPECT(cfg.telemetry.snapshot_interval_seconds == 5);
    BO_EXPECT(cfg.telemetry.log_summary_interval_seconds == 15);

    BO_EXPECT(cfg.diagnostics.log_graphics_probe == true);
    BO_EXPECT(cfg.diagnostics.log_mod_conflicts == true);
    BO_EXPECT(cfg.diagnostics.dump_probe_report == true);
    BO_EXPECT(cfg.diagnostics.dump_engine_probe == true);

    BO_EXPECT(cfg.coexistence.yield_to_sodium_plus == true);
    BO_EXPECT(cfg.coexistence.yield_to_bedrock_tools == true);

    bo::OptimizerConfig copy = cfg;
    const auto warnings = bo::validateAndNormalize(copy);
    BO_EXPECT(warnings.empty());
    BO_EXPECT(copy == cfg);
}

void testProfileAndTriggerModeValidation() {
    BO_EXPECT(bo::isValidProfile("auto"));
    BO_EXPECT(bo::isValidProfile("client"));
    BO_EXPECT(bo::isValidProfile("host"));
    BO_EXPECT(!bo::isValidProfile(""));
    BO_EXPECT(!bo::isValidProfile("CLIENT"));

    BO_EXPECT(bo::isValidHostTriggerMode("manual"));
    BO_EXPECT(bo::isValidHostTriggerMode("delay"));
    BO_EXPECT(!bo::isValidHostTriggerMode(""));
    BO_EXPECT(!bo::isValidHostTriggerMode("auto"));
    BO_EXPECT(!bo::isValidHostTriggerMode("MANUAL"));

    BO_EXPECT(bo::resolveEffectiveProfile("host") == "host");
    BO_EXPECT(bo::resolveEffectiveProfile("client") == "client");
    BO_EXPECT(bo::resolveEffectiveProfile("auto") == "client");
    BO_EXPECT(bo::resolveEffectiveProfile("unknown") == "client");
}

void testClampingAndNormalization() {
    bo::OptimizerConfig cfg{};
    cfg.version = 99;
    cfg.profile = "ultra_turbo";
    cfg.safe_mode.max_boot_strikes = 0;
    cfg.safe_mode.boot_grace_seconds = 1;
    cfg.client.target_fps = 12;
    cfg.host.max_present_fps = 1;
    cfg.host.render_every_n_frames = -3;
    cfg.host.headless_delay_seconds = -10;
    cfg.host.trigger_mode = "instant";
    cfg.host.double_tap_window_ms = 50;
    cfg.telemetry.snapshot_interval_seconds = 0;
    cfg.telemetry.log_summary_interval_seconds = 2;

    auto warnings = bo::validateAndNormalize(cfg);
    BO_EXPECT(warnings.size() == 12);
    BO_EXPECT(cfg.version == bo::kConfigSchemaVersion);
    BO_EXPECT(cfg.profile == "client");
    BO_EXPECT(cfg.safe_mode.max_boot_strikes == bo::kMinBootStrikes);
    BO_EXPECT(cfg.safe_mode.boot_grace_seconds == bo::kMinBootGraceSeconds);
    BO_EXPECT(cfg.client.target_fps == bo::kMinClientTargetFps);
    BO_EXPECT(cfg.host.max_present_fps == bo::kMinHostMaxPresentFps);
    BO_EXPECT(cfg.host.render_every_n_frames == bo::kMinHostRenderEveryN);
    BO_EXPECT(cfg.host.headless_delay_seconds == bo::kMinHostHeadlessDelaySeconds);
    BO_EXPECT(cfg.host.trigger_mode == "manual");
    BO_EXPECT(cfg.host.double_tap_window_ms == bo::kMinHostDoubleTapWindowMs);
    BO_EXPECT(cfg.telemetry.snapshot_interval_seconds == bo::kMinTelemetrySnapshotIntervalSeconds);
    BO_EXPECT(cfg.telemetry.log_summary_interval_seconds ==
              bo::kMinTelemetryLogSummaryIntervalSeconds);

    cfg.safe_mode.max_boot_strikes = 42;
    cfg.safe_mode.boot_grace_seconds = 999;
    cfg.client.target_fps = 240;
    cfg.host.max_present_fps = 120;
    cfg.host.render_every_n_frames = 500;
    cfg.host.headless_delay_seconds = 900;
    cfg.host.trigger_mode = "delay";
    cfg.host.double_tap_window_ms = 5000;
    cfg.telemetry.snapshot_interval_seconds = 999;
    cfg.telemetry.log_summary_interval_seconds = 999;
    cfg.profile = "host";
    warnings = bo::validateAndNormalize(cfg);
    BO_EXPECT(warnings.size() == 9);
    BO_EXPECT(cfg.profile == "host");
    BO_EXPECT(cfg.host.trigger_mode == "delay");
    BO_EXPECT(cfg.safe_mode.max_boot_strikes == bo::kMaxBootStrikes);
    BO_EXPECT(cfg.safe_mode.boot_grace_seconds == bo::kMaxBootGraceSeconds);
    BO_EXPECT(cfg.client.target_fps == bo::kMaxClientTargetFps);
    BO_EXPECT(cfg.host.max_present_fps == bo::kMaxHostMaxPresentFps);
    BO_EXPECT(cfg.host.render_every_n_frames == bo::kMaxHostRenderEveryN);
    BO_EXPECT(cfg.host.headless_delay_seconds == bo::kMaxHostHeadlessDelaySeconds);
    BO_EXPECT(cfg.host.double_tap_window_ms == bo::kMaxHostDoubleTapWindowMs);
    BO_EXPECT(cfg.telemetry.snapshot_interval_seconds == bo::kMaxTelemetrySnapshotIntervalSeconds);
    BO_EXPECT(cfg.telemetry.log_summary_interval_seconds ==
              bo::kMaxTelemetryLogSummaryIntervalSeconds);

    // Negative client target_fps normalizes to 0 (uncapped).
    cfg.client.target_fps = -15;
    warnings = bo::validateAndNormalize(cfg);
    BO_EXPECT(warnings.size() == 1);
    BO_EXPECT(cfg.client.target_fps == 0);

    // Uncapped 0 and "auto" profile produce zero warnings.
    cfg.profile = "auto";
    warnings = bo::validateAndNormalize(cfg);
    BO_EXPECT(warnings.empty());
}

void testJsonRoundTrip() {
    bo::OptimizerConfig original{};
    original.enabled = false;
    original.profile = "host";
    original.safe_mode.max_boot_strikes = 4;
    original.safe_mode.boot_grace_seconds = 25;
    original.safe_mode.force_safe_mode = true;
    original.safe_mode.reset_strikes_now = true;
    original.client.target_fps = 60;
    original.client.precise_pacing = false;
    original.host.headless_render_bypass = true;
    original.host.blackout_clear = false;
    original.host.max_present_fps = 15;
    original.host.render_every_n_frames = 30;
    original.host.headless_delay_seconds = 45;
    original.host.trigger_mode = "delay";
    original.host.double_tap_to_wake = false;
    original.host.double_tap_window_ms = 650;
    original.host.show_blackout_button = false;
    original.telemetry.enabled = false;
    original.telemetry.snapshot_interval_seconds = 10;
    original.telemetry.log_summary_interval_seconds = 45;
    original.diagnostics.log_graphics_probe = false;
    original.diagnostics.log_mod_conflicts = true;
    original.diagnostics.dump_probe_report = false;
    original.diagnostics.dump_engine_probe = false;
    original.coexistence.yield_to_sodium_plus = false;
    original.coexistence.yield_to_bedrock_tools = true;

    const std::string serialized = bo::serializeConfigJson(original, 2);
    const auto parsed = bo::parseConfigJson(serialized);
    BO_EXPECT(parsed.ok);
    BO_EXPECT(parsed.warnings.empty());
    BO_EXPECT(parsed.error.empty());
    BO_EXPECT(parsed.config == original);
}

void testSmoothV1V2V3ToV4UpgradeParsing() {
    constexpr const char* kV1Json = R"({
        "version": 1,
        "enabled": true,
        "profile": "host",
        "safe_mode": {
            "max_boot_strikes": 3,
            "boot_grace_seconds": 12,
            "force_safe_mode": false
        },
        "diagnostics": {
            "log_graphics_probe": false,
            "log_mod_conflicts": true,
            "dump_probe_report": true
        },
        "coexistence": {
            "yield_to_sodium_plus": true,
            "yield_to_bedrock_tools": false
        }
    })";

    const auto parsedV1 = bo::parseConfigJson(kV1Json);
    BO_EXPECT(parsedV1.ok);
    BO_EXPECT(parsedV1.config.version == 4);
    BO_EXPECT(parsedV1.config.enabled == true);
    BO_EXPECT(parsedV1.config.profile == "host");
    BO_EXPECT(parsedV1.config.safe_mode.max_boot_strikes == 3);
    BO_EXPECT(parsedV1.config.safe_mode.boot_grace_seconds == 12);
    BO_EXPECT(parsedV1.config.safe_mode.reset_strikes_now == false);
    BO_EXPECT(parsedV1.config.client.target_fps == 0);
    BO_EXPECT(parsedV1.config.client.precise_pacing == true);
    BO_EXPECT(parsedV1.config.host.headless_render_bypass == true);
    BO_EXPECT(parsedV1.config.host.blackout_clear == true);
    BO_EXPECT(parsedV1.config.host.max_present_fps == 10);
    BO_EXPECT(parsedV1.config.host.render_every_n_frames == 0);
    BO_EXPECT(parsedV1.config.host.headless_delay_seconds == 30);
    BO_EXPECT(parsedV1.config.host.trigger_mode == "manual");
    BO_EXPECT(parsedV1.config.host.double_tap_to_wake == true);
    BO_EXPECT(parsedV1.config.host.double_tap_window_ms == 400);
    BO_EXPECT(parsedV1.config.host.show_blackout_button == true);
    BO_EXPECT(parsedV1.config.telemetry.enabled == true);
    BO_EXPECT(parsedV1.config.telemetry.snapshot_interval_seconds == 5);
    BO_EXPECT(parsedV1.config.telemetry.log_summary_interval_seconds == 15);
    BO_EXPECT(parsedV1.config.diagnostics.log_graphics_probe == false);
    BO_EXPECT(parsedV1.config.diagnostics.dump_engine_probe == true);
    BO_EXPECT(parsedV1.config.coexistence.yield_to_bedrock_tools == false);
    BO_EXPECT(parsedV1.warnings.size() == 1); // version 1 -> 4 normalization warning only

    constexpr const char* kV2Json = R"({
        "version": 2,
        "enabled": true,
        "profile": "host",
        "safe_mode": {
            "max_boot_strikes": 2,
            "boot_grace_seconds": 10,
            "force_safe_mode": false,
            "reset_strikes_now": false
        },
        "client": {
            "target_fps": 60,
            "precise_pacing": true
        },
        "host": {
            "headless_render_bypass": true,
            "blackout_clear": true,
            "max_present_fps": 15,
            "render_every_n_frames": 15
        },
        "telemetry": {
            "enabled": true,
            "snapshot_interval_seconds": 5,
            "log_summary_interval_seconds": 15
        },
        "diagnostics": {
            "log_graphics_probe": true,
            "log_mod_conflicts": true,
            "dump_probe_report": true
        },
        "coexistence": {
            "yield_to_sodium_plus": true,
            "yield_to_bedrock_tools": true
        }
    })";

    const auto parsedV2 = bo::parseConfigJson(kV2Json);
    BO_EXPECT(parsedV2.ok);
    BO_EXPECT(parsedV2.config.version == 4);
    BO_EXPECT(parsedV2.config.profile == "host");
    BO_EXPECT(parsedV2.config.client.target_fps == 60);
    BO_EXPECT(parsedV2.config.host.max_present_fps == 15);
    BO_EXPECT(parsedV2.config.host.render_every_n_frames == 15);
    BO_EXPECT(parsedV2.config.host.headless_delay_seconds == 30);
    BO_EXPECT(parsedV2.config.host.trigger_mode == "manual");
    BO_EXPECT(parsedV2.config.host.double_tap_to_wake == true);
    BO_EXPECT(parsedV2.config.host.double_tap_window_ms == 400);
    BO_EXPECT(parsedV2.config.host.show_blackout_button == true);
    BO_EXPECT(parsedV2.config.diagnostics.dump_engine_probe == true);
    BO_EXPECT(parsedV2.warnings.size() == 1); // version 2 -> 4 normalization warning only

    constexpr const char* kV3Json = R"({
        "version": 3,
        "enabled": true,
        "profile": "host",
        "safe_mode": {
            "max_boot_strikes": 2,
            "boot_grace_seconds": 10,
            "force_safe_mode": false,
            "reset_strikes_now": false
        },
        "client": {
            "target_fps": 0,
            "precise_pacing": true
        },
        "host": {
            "headless_render_bypass": true,
            "blackout_clear": true,
            "max_present_fps": 10,
            "render_every_n_frames": 0,
            "headless_delay_seconds": 45
        },
        "telemetry": {
            "enabled": true,
            "snapshot_interval_seconds": 5,
            "log_summary_interval_seconds": 15
        },
        "diagnostics": {
            "log_graphics_probe": true,
            "log_mod_conflicts": true,
            "dump_probe_report": true
        },
        "coexistence": {
            "yield_to_sodium_plus": true,
            "yield_to_bedrock_tools": true
        }
    })";

    const auto parsedV3 = bo::parseConfigJson(kV3Json);
    BO_EXPECT(parsedV3.ok);
    BO_EXPECT(parsedV3.config.version == 4);
    BO_EXPECT(parsedV3.config.host.headless_delay_seconds == 45);
    BO_EXPECT(parsedV3.config.host.trigger_mode == "manual");
    BO_EXPECT(parsedV3.config.host.double_tap_to_wake == true);
    BO_EXPECT(parsedV3.config.host.double_tap_window_ms == 400);
    BO_EXPECT(parsedV3.config.host.show_blackout_button == true);
    BO_EXPECT(parsedV3.config.diagnostics.dump_engine_probe == true);
    BO_EXPECT(parsedV3.warnings.size() == 1); // version 3 -> 4 normalization warning only
}

void testMalformedAndLegacyJson() {
    const auto invalidJson = bo::parseConfigJson("{ not valid json");
    BO_EXPECT(!invalidJson.ok);
    BO_EXPECT(!invalidJson.error.empty());

    const auto nonObject = bo::parseConfigJson("[1, 2, 3]");
    BO_EXPECT(!nonObject.ok);
    BO_EXPECT(!nonObject.error.empty());

    const auto legacyAndWrongTypes = bo::parseConfigJson(R"({
        "schema_version": 1,
        "enabled": "yes",
        "profile": "bogus",
        "safe_mode": {
            "max_boot_strikes": -5,
            "boot_grace_seconds": 120,
            "reset_strikes_now": "nope"
        },
        "client": "bad",
        "host": {
            "max_present_fps": 2,
            "render_every_n_frames": 999,
            "headless_delay_seconds": 9999,
            "trigger_mode": "invalid_mode",
            "double_tap_window_ms": 99999,
            "double_tap_to_wake": "yes",
            "show_blackout_button": 123
        },
        "telemetry": 123,
        "diagnostics": "bad"
    })");
    BO_EXPECT(legacyAndWrongTypes.ok);
    BO_EXPECT(legacyAndWrongTypes.config.version == 4);
    BO_EXPECT(legacyAndWrongTypes.config.enabled == true);
    BO_EXPECT(legacyAndWrongTypes.config.profile == "client");
    BO_EXPECT(legacyAndWrongTypes.config.safe_mode.max_boot_strikes == 1);
    BO_EXPECT(legacyAndWrongTypes.config.safe_mode.boot_grace_seconds == 60);
    BO_EXPECT(legacyAndWrongTypes.config.safe_mode.reset_strikes_now == false);
    BO_EXPECT(legacyAndWrongTypes.config.host.max_present_fps == 4);
    BO_EXPECT(legacyAndWrongTypes.config.host.render_every_n_frames == 120);
    BO_EXPECT(legacyAndWrongTypes.config.host.headless_delay_seconds == 300);
    BO_EXPECT(legacyAndWrongTypes.config.host.trigger_mode == "manual");
    BO_EXPECT(legacyAndWrongTypes.config.host.double_tap_window_ms == 1000);
    BO_EXPECT(legacyAndWrongTypes.config.host.double_tap_to_wake == true);
    BO_EXPECT(legacyAndWrongTypes.config.host.show_blackout_button == true);
    BO_EXPECT(legacyAndWrongTypes.config.diagnostics.log_graphics_probe == true);
    BO_EXPECT(legacyAndWrongTypes.config.diagnostics.dump_engine_probe == true);
    BO_EXPECT(legacyAndWrongTypes.warnings.size() >= 15);
}

void testSchemaGenerationValidity() {
    const std::string schemaStr = bo::generateConfigSchemaJson(2);
    const auto schema = nlohmann::json::parse(schemaStr);

    BO_EXPECT(schema.is_object());
    BO_EXPECT(schema.at("type") == "object");
    BO_EXPECT(schema.at("title") == "Bedrock Optimizer Config");
    BO_EXPECT(schema.contains("properties"));

    const auto& props = schema.at("properties");
    BO_EXPECT(props.at("version").at("type") == "integer");
    BO_EXPECT(props.at("version").at("readOnly") == true);
    BO_EXPECT(props.at("version").at("default") == 4);

    BO_EXPECT(props.at("enabled").at("type") == "boolean");
    BO_EXPECT(props.at("enabled").at("default") == true);

    BO_EXPECT(props.at("profile").at("type") == "string");
    BO_EXPECT(props.at("profile").at("default") == "client");
    BO_EXPECT(props.at("profile").at("enum").size() == 3);

    const auto& smProps = props.at("safe_mode").at("properties");
    BO_EXPECT(smProps.at("max_boot_strikes").at("minimum") == 1);
    BO_EXPECT(smProps.at("max_boot_strikes").at("maximum") == 10);
    BO_EXPECT(smProps.at("max_boot_strikes").at("default") == 2);
    BO_EXPECT(smProps.at("boot_grace_seconds").at("minimum") == 3);
    BO_EXPECT(smProps.at("boot_grace_seconds").at("maximum") == 60);
    BO_EXPECT(smProps.at("boot_grace_seconds").at("default") == 10);
    BO_EXPECT(smProps.at("force_safe_mode").at("default") == false);
    BO_EXPECT(smProps.at("reset_strikes_now").at("default") == false);

    const auto& clientProps = props.at("client").at("properties");
    BO_EXPECT(clientProps.at("target_fps").at("minimum") == 0);
    BO_EXPECT(clientProps.at("target_fps").at("maximum") == 120);
    BO_EXPECT(clientProps.at("target_fps").at("default") == 0);
    BO_EXPECT(clientProps.at("precise_pacing").at("default") == true);

    const auto& hostProps = props.at("host").at("properties");
    BO_EXPECT(hostProps.at("headless_render_bypass").at("default") == true);
    BO_EXPECT(hostProps.at("blackout_clear").at("default") == true);
    BO_EXPECT(hostProps.at("max_present_fps").at("minimum") == 4);
    BO_EXPECT(hostProps.at("max_present_fps").at("maximum") == 30);
    BO_EXPECT(hostProps.at("max_present_fps").at("default") == 10);
    BO_EXPECT(hostProps.at("render_every_n_frames").at("minimum") == 0);
    BO_EXPECT(hostProps.at("render_every_n_frames").at("maximum") == 120);
    BO_EXPECT(hostProps.at("render_every_n_frames").at("default") == 0);
    BO_EXPECT(hostProps.at("headless_delay_seconds").at("minimum") == 0);
    BO_EXPECT(hostProps.at("headless_delay_seconds").at("maximum") == 300);
    BO_EXPECT(hostProps.at("headless_delay_seconds").at("default") == 30);
    BO_EXPECT(hostProps.at("trigger_mode").at("type") == "string");
    BO_EXPECT(hostProps.at("trigger_mode").at("default") == "manual");
    BO_EXPECT(hostProps.at("trigger_mode").at("enum").size() == 2);
    BO_EXPECT(hostProps.at("double_tap_to_wake").at("default") == true);
    BO_EXPECT(hostProps.at("double_tap_window_ms").at("minimum") == 150);
    BO_EXPECT(hostProps.at("double_tap_window_ms").at("maximum") == 1000);
    BO_EXPECT(hostProps.at("double_tap_window_ms").at("default") == 400);
    BO_EXPECT(hostProps.at("show_blackout_button").at("default") == true);
    BO_EXPECT(props.at("host").at("default").at("trigger_mode") == "manual");
    BO_EXPECT(props.at("host").at("default").at("double_tap_window_ms") == 400);

    const auto& telProps = props.at("telemetry").at("properties");
    BO_EXPECT(telProps.at("enabled").at("default") == true);
    BO_EXPECT(telProps.at("snapshot_interval_seconds").at("minimum") == 1);
    BO_EXPECT(telProps.at("snapshot_interval_seconds").at("maximum") == 60);
    BO_EXPECT(telProps.at("snapshot_interval_seconds").at("default") == 5);
    BO_EXPECT(telProps.at("log_summary_interval_seconds").at("minimum") == 5);
    BO_EXPECT(telProps.at("log_summary_interval_seconds").at("maximum") == 300);
    BO_EXPECT(telProps.at("log_summary_interval_seconds").at("default") == 15);

    const auto& diagProps = props.at("diagnostics").at("properties");
    BO_EXPECT(diagProps.at("log_graphics_probe").at("default") == true);
    BO_EXPECT(diagProps.at("log_mod_conflicts").at("default") == true);
    BO_EXPECT(diagProps.at("dump_probe_report").at("default") == true);
    BO_EXPECT(diagProps.at("dump_engine_probe").at("default") == true);
    BO_EXPECT(props.at("diagnostics").at("default").at("dump_engine_probe") == true);

    const auto& coexProps = props.at("coexistence").at("properties");
    BO_EXPECT(coexProps.at("yield_to_sodium_plus").at("default") == true);
    BO_EXPECT(coexProps.at("yield_to_bedrock_tools").at("default") == true);
    const std::string sodiumDesc = coexProps.at("yield_to_sodium_plus").at("description");
    const std::string toolsDesc = coexProps.at("yield_to_bedrock_tools").at("description");
    BO_EXPECT(sodiumDesc.find("glDraw*") != std::string::npos);
    BO_EXPECT(sodiumDesc.find("eglSwapBuffers") != std::string::npos);
    BO_EXPECT(toolsDesc.find("glDraw*") != std::string::npos);
    BO_EXPECT(toolsDesc.find("eglSwapBuffers") != std::string::npos);
}

} // namespace

int main() {
    testDefaults();
    testProfileAndTriggerModeValidation();
    testClampingAndNormalization();
    testJsonRoundTrip();
    testSmoothV1V2V3ToV4UpgradeParsing();
    testMalformedAndLegacyJson();
    testSchemaGenerationValidity();

    if (gFailures > 0) {
        std::cerr << "test_config failed with " << gFailures << " error(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "test_config passed\n";
    return EXIT_SUCCESS;
}
