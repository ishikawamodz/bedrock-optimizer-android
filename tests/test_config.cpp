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
    BO_EXPECT(cfg.version == 3);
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

    BO_EXPECT(cfg.telemetry.enabled == true);
    BO_EXPECT(cfg.telemetry.snapshot_interval_seconds == 5);
    BO_EXPECT(cfg.telemetry.log_summary_interval_seconds == 15);

    BO_EXPECT(cfg.diagnostics.log_graphics_probe == true);
    BO_EXPECT(cfg.diagnostics.log_mod_conflicts == true);
    BO_EXPECT(cfg.diagnostics.dump_probe_report == true);

    BO_EXPECT(cfg.coexistence.yield_to_sodium_plus == true);
    BO_EXPECT(cfg.coexistence.yield_to_bedrock_tools == true);

    bo::OptimizerConfig copy = cfg;
    const auto warnings = bo::validateAndNormalize(copy);
    BO_EXPECT(warnings.empty());
    BO_EXPECT(copy == cfg);
}

void testProfileResolution() {
    BO_EXPECT(bo::isValidProfile("auto"));
    BO_EXPECT(bo::isValidProfile("client"));
    BO_EXPECT(bo::isValidProfile("host"));
    BO_EXPECT(!bo::isValidProfile(""));
    BO_EXPECT(!bo::isValidProfile("CLIENT"));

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
    cfg.telemetry.snapshot_interval_seconds = 0;
    cfg.telemetry.log_summary_interval_seconds = 2;

    auto warnings = bo::validateAndNormalize(cfg);
    BO_EXPECT(warnings.size() == 10);
    BO_EXPECT(cfg.version == bo::kConfigSchemaVersion);
    BO_EXPECT(cfg.profile == "client");
    BO_EXPECT(cfg.safe_mode.max_boot_strikes == bo::kMinBootStrikes);
    BO_EXPECT(cfg.safe_mode.boot_grace_seconds == bo::kMinBootGraceSeconds);
    BO_EXPECT(cfg.client.target_fps == bo::kMinClientTargetFps);
    BO_EXPECT(cfg.host.max_present_fps == bo::kMinHostMaxPresentFps);
    BO_EXPECT(cfg.host.render_every_n_frames == bo::kMinHostRenderEveryN);
    BO_EXPECT(cfg.host.headless_delay_seconds == bo::kMinHostHeadlessDelaySeconds);
    BO_EXPECT(cfg.telemetry.snapshot_interval_seconds == bo::kMinTelemetrySnapshotIntervalSeconds);
    BO_EXPECT(cfg.telemetry.log_summary_interval_seconds ==
              bo::kMinTelemetryLogSummaryIntervalSeconds);

    cfg.safe_mode.max_boot_strikes = 42;
    cfg.safe_mode.boot_grace_seconds = 999;
    cfg.client.target_fps = 240;
    cfg.host.max_present_fps = 120;
    cfg.host.render_every_n_frames = 500;
    cfg.host.headless_delay_seconds = 900;
    cfg.telemetry.snapshot_interval_seconds = 999;
    cfg.telemetry.log_summary_interval_seconds = 999;
    cfg.profile = "host";
    warnings = bo::validateAndNormalize(cfg);
    BO_EXPECT(warnings.size() == 8);
    BO_EXPECT(cfg.profile == "host");
    BO_EXPECT(cfg.safe_mode.max_boot_strikes == bo::kMaxBootStrikes);
    BO_EXPECT(cfg.safe_mode.boot_grace_seconds == bo::kMaxBootGraceSeconds);
    BO_EXPECT(cfg.client.target_fps == bo::kMaxClientTargetFps);
    BO_EXPECT(cfg.host.max_present_fps == bo::kMaxHostMaxPresentFps);
    BO_EXPECT(cfg.host.render_every_n_frames == bo::kMaxHostRenderEveryN);
    BO_EXPECT(cfg.host.headless_delay_seconds == bo::kMaxHostHeadlessDelaySeconds);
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
    original.telemetry.enabled = false;
    original.telemetry.snapshot_interval_seconds = 10;
    original.telemetry.log_summary_interval_seconds = 45;
    original.diagnostics.log_graphics_probe = false;
    original.diagnostics.log_mod_conflicts = true;
    original.diagnostics.dump_probe_report = false;
    original.coexistence.yield_to_sodium_plus = false;
    original.coexistence.yield_to_bedrock_tools = true;

    const std::string serialized = bo::serializeConfigJson(original, 2);
    const auto parsed = bo::parseConfigJson(serialized);
    BO_EXPECT(parsed.ok);
    BO_EXPECT(parsed.warnings.empty());
    BO_EXPECT(parsed.error.empty());
    BO_EXPECT(parsed.config == original);
}

void testSmoothV1AndV2ToV3UpgradeParsing() {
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
    BO_EXPECT(parsedV1.config.version == 3);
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
    BO_EXPECT(parsedV1.config.telemetry.enabled == true);
    BO_EXPECT(parsedV1.config.telemetry.snapshot_interval_seconds == 5);
    BO_EXPECT(parsedV1.config.telemetry.log_summary_interval_seconds == 15);
    BO_EXPECT(parsedV1.config.diagnostics.log_graphics_probe == false);
    BO_EXPECT(parsedV1.config.coexistence.yield_to_bedrock_tools == false);
    BO_EXPECT(parsedV1.warnings.size() == 1); // version 1 -> 3 normalization warning only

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
    BO_EXPECT(parsedV2.config.version == 3);
    BO_EXPECT(parsedV2.config.profile == "host");
    BO_EXPECT(parsedV2.config.client.target_fps == 60);
    BO_EXPECT(parsedV2.config.host.max_present_fps == 15);
    BO_EXPECT(parsedV2.config.host.render_every_n_frames == 15);
    BO_EXPECT(parsedV2.config.host.headless_delay_seconds == 30);
    BO_EXPECT(parsedV2.warnings.size() == 1); // version 2 -> 3 normalization warning only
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
            "headless_delay_seconds": 9999
        },
        "telemetry": 123,
        "diagnostics": "bad"
    })");
    BO_EXPECT(legacyAndWrongTypes.ok);
    BO_EXPECT(legacyAndWrongTypes.config.version == 3);
    BO_EXPECT(legacyAndWrongTypes.config.enabled == true);
    BO_EXPECT(legacyAndWrongTypes.config.profile == "client");
    BO_EXPECT(legacyAndWrongTypes.config.safe_mode.max_boot_strikes == 1);
    BO_EXPECT(legacyAndWrongTypes.config.safe_mode.boot_grace_seconds == 60);
    BO_EXPECT(legacyAndWrongTypes.config.safe_mode.reset_strikes_now == false);
    BO_EXPECT(legacyAndWrongTypes.config.host.max_present_fps == 4);
    BO_EXPECT(legacyAndWrongTypes.config.host.render_every_n_frames == 120);
    BO_EXPECT(legacyAndWrongTypes.config.host.headless_delay_seconds == 300);
    BO_EXPECT(legacyAndWrongTypes.config.diagnostics.log_graphics_probe == true);
    BO_EXPECT(legacyAndWrongTypes.warnings.size() >= 11);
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
    BO_EXPECT(props.at("version").at("default") == 3);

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
    BO_EXPECT(props.at("host").at("default").at("headless_delay_seconds") == 30);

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
    testProfileResolution();
    testClampingAndNormalization();
    testJsonRoundTrip();
    testSmoothV1AndV2ToV3UpgradeParsing();
    testMalformedAndLegacyJson();
    testSchemaGenerationValidity();

    if (gFailures > 0) {
        std::cerr << "test_config failed with " << gFailures << " error(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "test_config passed\n";
    return EXIT_SUCCESS;
}
