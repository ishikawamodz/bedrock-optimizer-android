#include "bo/Config.hpp"
#include "bo/SafeMode.hpp"

#include <filesystem>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: config_generator <output-config-dir>\n";
        return 2;
    }

    const std::filesystem::path outputDir = argv[1];
    const bo::OptimizerConfig defaults{};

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
