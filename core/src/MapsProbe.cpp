#include "bo/MapsProbe.hpp"

#include "bo/SafeMode.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

namespace bo {

namespace {

using OrderedJson = nlohmann::ordered_json;

std::string toLowerAscii(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (unsigned char ch : input) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

std::string_view trimWhitespace(std::string_view sv) {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) {
        sv.remove_suffix(1);
    }
    return sv;
}

std::string_view stripDeletedSuffix(std::string_view path) {
    constexpr std::string_view kDeleted = " (deleted)";
    if (path.size() > kDeleted.size() &&
        path.substr(path.size() - kDeleted.size()) == kDeleted) {
        path.remove_suffix(kDeleted.size());
    }
    return trimWhitespace(path);
}

std::string_view extractPathnameFromMapsLine(std::string_view line) {
    line = trimWhitespace(line);
    if (line.empty()) {
        return {};
    }

    // Standard /proc/self/maps columns:
    // 0: address-range, 1: perms, 2: offset, 3: dev, 4: inode, [5+: pathname]
    std::size_t pos = 0;
    for (int col = 0; col < 5; ++col) {
        while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos]))) {
            ++pos;
        }
        if (pos >= line.size()) {
            return {};
        }
        const std::size_t start = pos;
        while (pos < line.size() && !std::isspace(static_cast<unsigned char>(line[pos]))) {
            ++pos;
        }
        // Basic structural validation: column 0 must contain '-', column 1 has 4 chars.
        if (col == 0 && line.substr(start, pos - start).find('-') == std::string_view::npos) {
            return {};
        }
        if (col == 1 && (pos - start) != 4) {
            return {};
        }
    }

    while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos]))) {
        ++pos;
    }
    if (pos >= line.size()) {
        return {};
    }

    return stripDeletedSuffix(line.substr(pos));
}

bool isSharedLibraryPath(std::string_view path) {
    if (path.empty() || path.front() != '/') {
        return false;
    }
    const auto slashPos = path.rfind('/');
    const std::string_view base = (slashPos == std::string_view::npos) ? path : path.substr(slashPos + 1);
    const std::string lowerBase = toLowerAscii(base);
    if (lowerBase.size() >= 3 && lowerBase.ends_with(".so")) {
        return true;
    }
    return lowerBase.find(".so.") != std::string::npos;
}

std::string extractBasenameLower(std::string_view path) {
    const auto slashPos = path.rfind('/');
    const std::string_view base = (slashPos == std::string_view::npos) ? path : path.substr(slashPos + 1);
    return toLowerAscii(base);
}

bool matchesLibraryName(std::string_view lowerBase, std::string_view exactSoName) {
    if (lowerBase == exactSoName) {
        return true;
    }
    if (lowerBase.size() > exactSoName.size() + 1 &&
        lowerBase.starts_with(exactSoName) &&
        lowerBase[exactSoName.size()] == '.') {
        return true;
    }
    return false;
}

bool isSystemCryptoPath(std::string_view lowerPath) {
    return lowerPath.starts_with("/system/") || lowerPath.starts_with("/apex/") ||
           lowerPath.starts_with("/vendor/lib");
}

} // namespace

std::string_view toString(GraphicsBackend backend) noexcept {
    switch (backend) {
    case GraphicsBackend::Vulkan:
        return "Vulkan";
    case GraphicsBackend::OpenGLES:
        return "OpenGLES";
    case GraphicsBackend::VulkanAndGLES:
        return "VulkanAndGLES";
    case GraphicsBackend::Unknown:
        return "Unknown";
    }
    return "Unknown";
}

MapsProbeResult parseProcMaps(std::string_view mapsContent,
                              const CoexistenceConfig& coexistenceConfig) {
    MapsProbeResult result;
    result.read_ok = true;

    std::set<std::string> uniqueLibraries;
    std::set<std::string> detectedModSet;

    std::size_t lineStart = 0;
    while (lineStart <= mapsContent.size()) {
        const auto lineEnd = mapsContent.find('\n', lineStart);
        std::string_view line;
        if (lineEnd == std::string_view::npos) {
            line = mapsContent.substr(lineStart);
        } else {
            line = mapsContent.substr(lineStart, lineEnd - lineStart);
        }

        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }

        if (!trimWhitespace(line).empty()) {
            ++result.total_lines;
            const std::string_view pathname = extractPathnameFromMapsLine(line);
            if (isSharedLibraryPath(pathname)) {
                uniqueLibraries.emplace(pathname);
            }
        }

        if (lineEnd == std::string_view::npos) {
            break;
        }
        lineStart = lineEnd + 1;
    }

    result.mapped_libraries.assign(uniqueLibraries.begin(), uniqueLibraries.end());
    result.mapped_libraries_count = result.mapped_libraries.size();

    for (const auto& libPath : result.mapped_libraries) {
        const std::string lowerPath = toLowerAscii(libPath);
        const std::string lowerBase = extractBasenameLower(libPath);

        if (matchesLibraryName(lowerBase, "libminecraftpe.so")) {
            result.has_minecraftpe = true;
        }
        if (matchesLibraryName(lowerBase, "libvulkan.so")) {
            result.has_vulkan = true;
        }
        if (matchesLibraryName(lowerBase, "libglesv3.so")) {
            result.has_glesv3 = true;
        }
        if (matchesLibraryName(lowerBase, "libglesv2.so")) {
            result.has_glesv2 = true;
        }
        if (matchesLibraryName(lowerBase, "libegl.so")) {
            result.has_egl = true;
        }

        const bool explicitSodiumPlus =
            lowerPath.find("sodium+") != std::string::npos ||
            lowerPath.find("sodium_plus") != std::string::npos ||
            lowerPath.find("sodiumplus") != std::string::npos;
        const bool nonSystemSodium =
            (lowerBase.find("sodium") != std::string::npos ||
             lowerPath.find("/sodium") != std::string::npos) &&
            !isSystemCryptoPath(lowerPath);
        if (explicitSodiumPlus || nonSystemSodium) {
            result.coexistence.sodium_plus_detected = true;
            detectedModSet.insert("Sodium+ (" + lowerBase + ")");
        }

        if (lowerBase.find("bedrocktools") != std::string::npos ||
            lowerBase.find("bedrock_tools") != std::string::npos ||
            lowerBase.find("bedrock-tools") != std::string::npos ||
            lowerPath.find("bedrocktools") != std::string::npos ||
            lowerPath.find("bedrock_tools") != std::string::npos) {
            result.coexistence.bedrock_tools_detected = true;
            detectedModSet.insert("BedrockTools (" + lowerBase + ")");
        }

        if (lowerBase.find("levioptimize") != std::string::npos ||
            lowerBase.find("levi_optimize") != std::string::npos ||
            lowerBase.find("levi-optimize") != std::string::npos ||
            lowerPath.find("levioptimize") != std::string::npos) {
            result.coexistence.levi_optimize_detected = true;
            detectedModSet.insert("LeviOptimize (" + lowerBase + ")");
        }
    }

    const bool hasGlesApi = result.has_glesv3 || result.has_glesv2;
    if (result.has_vulkan && hasGlesApi) {
        result.graphics_backend = GraphicsBackend::VulkanAndGLES;
    } else if (result.has_vulkan) {
        result.graphics_backend = GraphicsBackend::Vulkan;
    } else if (hasGlesApi || result.has_egl) {
        result.graphics_backend = GraphicsBackend::OpenGLES;
    } else {
        result.graphics_backend = GraphicsBackend::Unknown;
    }

    result.coexistence.detected_mods.assign(detectedModSet.begin(), detectedModSet.end());
    result.coexistence.yield_gles_hooks =
        (result.coexistence.sodium_plus_detected && coexistenceConfig.yield_to_sodium_plus) ||
        (result.coexistence.bedrock_tools_detected && coexistenceConfig.yield_to_bedrock_tools);

    return result;
}

MapsProbeResult probeCurrentProcessMaps(const CoexistenceConfig& coexistenceConfig) {
    MapsProbeResult failed;
    failed.read_ok = false;

    try {
        std::ifstream stream("/proc/self/maps", std::ios::in);
        if (!stream) {
            return failed;
        }
        std::ostringstream buffer;
        buffer << stream.rdbuf();
        if (stream.bad()) {
            return failed;
        }
        return parseProcMaps(buffer.str(), coexistenceConfig);
    } catch (...) {
        return failed;
    }
}

std::string formatProbeSummary(const MapsProbeResult& result) {
    if (!result.read_ok) {
        return "maps_probe=unavailable";
    }

    std::ostringstream oss;
    oss << "backend=" << toString(result.graphics_backend)
        << " minecraftpe=" << (result.has_minecraftpe ? "yes" : "no")
        << " vulkan=" << (result.has_vulkan ? "yes" : "no")
        << " glesv3=" << (result.has_glesv3 ? "yes" : "no")
        << " glesv2=" << (result.has_glesv2 ? "yes" : "no")
        << " egl=" << (result.has_egl ? "yes" : "no")
        << " libs=" << result.mapped_libraries_count
        << " yield_gles_hooks=" << (result.coexistence.yield_gles_hooks ? "true" : "false");

    if (!result.coexistence.detected_mods.empty()) {
        oss << " detected_mods=[";
        for (std::size_t i = 0; i < result.coexistence.detected_mods.size(); ++i) {
            if (i > 0) {
                oss << ", ";
            }
            oss << result.coexistence.detected_mods[i];
        }
        oss << "]";
    } else {
        oss << " detected_mods=[]";
    }

    return oss.str();
}

std::string formatProbeReportJson(const MapsProbeResult& result,
                                  std::string_view stage,
                                  std::string_view modVersion,
                                  std::string_view activeProfile,
                                  int indent) {
    OrderedJson json{
        {"mod_id", std::string(kModId)},
        {"mod_version", std::string(modVersion)},
        {"profile", std::string(activeProfile)},
        {"stage", std::string(stage)},
        {"read_ok", result.read_ok},
        {"total_lines", result.total_lines},
        {"mapped_libraries_count", result.mapped_libraries_count},
        {"graphics",
         OrderedJson{
             {"backend", std::string(toString(result.graphics_backend))},
             {"has_minecraftpe", result.has_minecraftpe},
             {"has_vulkan", result.has_vulkan},
             {"has_glesv3", result.has_glesv3},
             {"has_glesv2", result.has_glesv2},
             {"has_egl", result.has_egl},
         }},
        {"coexistence",
         OrderedJson{
             {"sodium_plus_detected", result.coexistence.sodium_plus_detected},
             {"bedrock_tools_detected", result.coexistence.bedrock_tools_detected},
             {"levi_optimize_detected", result.coexistence.levi_optimize_detected},
             {"yield_gles_hooks", result.coexistence.yield_gles_hooks},
             {"detected_mods", result.coexistence.detected_mods},
         }},
        {"mapped_libraries", result.mapped_libraries},
    };
    return json.dump(indent) + "\n";
}

bool writeProbeReportAtomically(const std::filesystem::path& outputPath,
                                const MapsProbeResult& result,
                                std::string_view stage,
                                std::string_view modVersion,
                                std::string_view activeProfile) {
    const std::string payload = formatProbeReportJson(result, stage, modVersion, activeProfile, 2);
    return writeFileAtomically(outputPath, payload);
}

} // namespace bo
