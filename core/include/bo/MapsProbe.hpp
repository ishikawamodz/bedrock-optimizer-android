#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "bo/Config.hpp"

namespace bo {

enum class GraphicsBackend {
    Vulkan,
    OpenGLES,
    VulkanAndGLES,
    Unknown,
};

[[nodiscard]] std::string_view toString(GraphicsBackend backend) noexcept;

struct CoexistencePlan {
    bool sodium_plus_detected = false;
    bool bedrock_tools_detected = false;
    bool levi_optimize_detected = false;
    bool yield_gles_hooks = false;
    std::vector<std::string> detected_mods{};

    bool operator==(const CoexistencePlan&) const = default;
};

struct MapsProbeResult {
    bool read_ok = false;
    std::size_t total_lines = 0;
    std::size_t mapped_libraries_count = 0;
    bool has_minecraftpe = false;
    bool has_vulkan = false;
    bool has_glesv3 = false;
    bool has_glesv2 = false;
    bool has_egl = false;
    GraphicsBackend graphics_backend = GraphicsBackend::Unknown;
    std::vector<std::string> mapped_libraries{};
    CoexistencePlan coexistence{};
};

[[nodiscard]] MapsProbeResult parseProcMaps(std::string_view mapsContent,
                                            const CoexistenceConfig& coexistenceConfig = {});

[[nodiscard]] MapsProbeResult
probeCurrentProcessMaps(const CoexistenceConfig& coexistenceConfig = {});

[[nodiscard]] std::string formatProbeSummary(const MapsProbeResult& result);

[[nodiscard]] std::string formatProbeReportJson(const MapsProbeResult& result,
                                                std::string_view stage,
                                                std::string_view modVersion,
                                                std::string_view activeProfile,
                                                int indent = 2);

[[nodiscard]] bool writeProbeReportAtomically(const std::filesystem::path& outputPath,
                                              const MapsProbeResult& result,
                                              std::string_view stage,
                                              std::string_view modVersion,
                                              std::string_view activeProfile);

} // namespace bo
