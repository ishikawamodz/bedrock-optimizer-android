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
    BO_EXPECT(cfg.version == 1);
    BO_EXPECT(cfg.enabled == true);
    BO_EXPECT(cfg.profile == "client");
    BO_EXPECT(cfg.safe_mode.max_boot_strikes == 2);
    BO_EXPECT(cfg.safe_mode.boot_grace_seconds == 10);
    BO_EXPECT(cfg.safe_mode.force_safe_mode == false);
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

void testClampingAndNormalization() {
    bo::OptimizerConfig cfg{};
    cfg.version = 99;
    cfg.profile = "ultra_turbo";
    cfg.safe_mode.max_boot_strikes = 0;
    cfg.safe_mode.boot_grace_seconds = 1;

    auto warnings = bo::validateAndNormalize(cfg);
    BO_EXPECT(warnings.size() == 4);
    BO_EXPECT(cfg.version == bo::kConfigSchemaVersion);
    BO_EXPECT(cfg.profile == "client");
    BO_EXPECT(cfg.safe_mode.max_boot_strikes == bo::kMinBootStrikes);
    BO_EXPECT(cfg.safe_mode.boot_grace_seconds == bo::kMinBootGraceSeconds);

    cfg.safe_mode.max_boot_strikes = 42;
    cfg.safe_mode.boot_grace_seconds = 999;
    cfg.profile = "host";
    warnings = bo::validateAndNormalize(cfg);
    BO_EXPECT(warnings.size() == 2);
    BO_EXPECT(cfg.profile == "host");
    BO_EXPECT(cfg.safe_mode.max_boot_strikes == bo::kMaxBootStrikes);
    BO_EXPECT(cfg.safe_mode.boot_grace_seconds == bo::kMaxBootGraceSeconds);

    cfg.profile = "auto";
    warnings = bo::validateAndNormalize(cfg);
    BO_EXPECT(warnings.empty());
    BO_EXPECT(bo::isValidProfile("auto"));
    BO_EXPECT(bo::isValidProfile("client"));
    BO_EXPECT(bo::isValidProfile("host"));
    BO_EXPECT(!bo::isValidProfile(""));
    BO_EXPECT(!bo::isValidProfile("CLIENT"));
}

void testJsonRoundTrip() {
    bo::OptimizerConfig original{};
    original.enabled = false;
    original.profile = "host";
    original.safe_mode.max_boot_strikes = 4;
    original.safe_mode.boot_grace_seconds = 25;
    original.safe_mode.force_safe_mode = true;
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
            "boot_grace_seconds": 120
        },
        "diagnostics": "bad"
    })");
    BO_EXPECT(legacyAndWrongTypes.ok);
    BO_EXPECT(legacyAndWrongTypes.config.version == 1);
    BO_EXPECT(legacyAndWrongTypes.config.enabled == true);
    BO_EXPECT(legacyAndWrongTypes.config.profile == "client");
    BO_EXPECT(legacyAndWrongTypes.config.safe_mode.max_boot_strikes == 1);
    BO_EXPECT(legacyAndWrongTypes.config.safe_mode.boot_grace_seconds == 60);
    BO_EXPECT(legacyAndWrongTypes.config.diagnostics.log_graphics_probe == true);
    BO_EXPECT(legacyAndWrongTypes.warnings.size() >= 5);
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
    BO_EXPECT(props.at("version").at("default") == 1);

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

    const auto& diagProps = props.at("diagnostics").at("properties");
    BO_EXPECT(diagProps.at("log_graphics_probe").at("default") == true);
    BO_EXPECT(diagProps.at("log_mod_conflicts").at("default") == true);
    BO_EXPECT(diagProps.at("dump_probe_report").at("default") == true);

    const auto& coexProps = props.at("coexistence").at("properties");
    BO_EXPECT(coexProps.at("yield_to_sodium_plus").at("default") == true);
    BO_EXPECT(coexProps.at("yield_to_bedrock_tools").at("default") == true);
}

} // namespace

int main() {
    testDefaults();
    testClampingAndNormalization();
    testJsonRoundTrip();
    testMalformedAndLegacyJson();
    testSchemaGenerationValidity();

    if (gFailures > 0) {
        std::cerr << "test_config failed with " << gFailures << " error(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "test_config passed\n";
    return EXIT_SUCCESS;
}
