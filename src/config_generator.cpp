#include "bo/Config.hpp"
#include "bo/SafeMode.hpp"

#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>

namespace {

void printUsage() {
    std::cerr << "Usage: config_generator <output-config-dir> [--profile client|host]\n";
}

} // namespace

int main(int argc, char** argv) {
    std::string outputDirArg;
    std::string profileArg = "client";

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--profile") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --profile requires an argument ('client' or 'host').\n";
                printUsage();
                return 2;
            }
            profileArg = argv[++i];
        } else if (arg.starts_with("--profile=")) {
            profileArg = std::string(arg.substr(10));
        } else if (arg == "--help" || arg == "-h") {
            printUsage();
            return 0;
        } else if (arg.starts_with("-")) {
            std::cerr << "Error: unknown option '" << arg << "'.\n";
            printUsage();
            return 2;
        } else if (outputDirArg.empty()) {
            outputDirArg = std::string(arg);
        } else {
            std::cerr << "Error: unexpected extra argument '" << arg << "'.\n";
            printUsage();
            return 2;
        }
    }

    if (outputDirArg.empty()) {
        printUsage();
        return 2;
    }

    if (profileArg != "client" && profileArg != "host") {
        std::cerr << "Error: unsupported profile '" << profileArg
                  << "'. Expected 'client' or 'host'.\n";
        return 2;
    }

    const std::filesystem::path outputDir = outputDirArg;
    bo::OptimizerConfig defaults{};
    if (profileArg == "host") {
        defaults.profile = "host";
        defaults.host.headless_render_bypass = true;
        defaults.host.trigger_mode = "manual";
        defaults.host.max_present_fps = 8;
        defaults.host.render_every_n_frames = 0;
        defaults.host.blackout_clear = true;
        defaults.host.double_tap_to_wake = true;
        defaults.host.show_blackout_button = true;
    } else {
        defaults.profile = "client";
    }

    const auto warnings = bo::validateAndNormalize(defaults);
    if (!warnings.empty()) {
        std::cerr << "Error: generated config defaults produced normalization warnings:\n";
        for (const auto& warning : warnings) {
            std::cerr << "  - " << warning << '\n';
        }
        return 1;
    }

    if (!bo::writeFileAtomically(outputDir / "config.json",
                                 bo::serializeConfigJson(defaults, 2))) {
        std::cerr << "Failed to write " << (outputDir / "config.json") << '\n';
        return 1;
    }

    if (!bo::writeFileAtomically(outputDir / "config.schema.json",
                                 bo::generateConfigSchemaJson(2))) {
        std::cerr << "Failed to write " << (outputDir / "config.schema.json") << '\n';
        return 1;
    }

    return 0;
}
