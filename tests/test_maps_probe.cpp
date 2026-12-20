#include "bo/MapsProbe.hpp"
#include "bo/Version.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include <nlohmann/json.hpp>

namespace {

int gFailures = 0;

void expect(bool condition, const char* expr, int line) {
    if (!condition) {
        std::cerr << "FAIL [test_maps_probe.cpp:" << line << "]: " << expr << '\n';
        ++gFailures;
    }
}

#define BO_EXPECT(expr) expect((expr), #expr, __LINE__)

void testDimensityVulkanOnlyMaps() {
    constexpr const char* kMaps = R"(
70a0000000-70a5000000 r-xp 00000000 fd:01 12345  /data/app/~~abc/com.mojang.minecraftpe-1/lib/arm64/libminecraftpe.so
70a5000000-70a5100000 rw-p 05000000 fd:01 12345  /data/app/~~abc/com.mojang.minecraftpe-1/lib/arm64/libminecraftpe.so
71b0000000-71b0080000 r-xp 00000000 fd:02 22222  /system/lib64/libvulkan.so
71b0100000-71b0900000 r-xp 00000000 fd:03 33333  /vendor/lib64/hw/vulkan.mali.so
71b0900000-71b0920000 rw-p 00000000 00:00 0      [anon:libc_malloc]
)";
    const auto result = bo::parseProcMaps(kMaps);
    BO_EXPECT(result.read_ok);
    BO_EXPECT(result.has_minecraftpe);
    BO_EXPECT(result.has_vulkan);
    BO_EXPECT(!result.has_glesv3);
    BO_EXPECT(!result.has_glesv2);
    BO_EXPECT(!result.has_egl);
    BO_EXPECT(result.graphics_backend == bo::GraphicsBackend::Vulkan);
    // Deduplication check: libminecraftpe.so appears twice -> counted once
    BO_EXPECT(result.mapped_libraries_count == 3);
    BO_EXPECT(!result.coexistence.yield_gles_hooks);
    BO_EXPECT(result.coexistence.detected_mods.empty());
}

void testHelioG99GlesOnlyMaps() {
    constexpr const char* kMaps = R"(
7200000000-7206000000 r-xp 00000000 fd:01 101  /data/app/com.mojang.minecraftpe/base.apk!/lib/arm64-v8a/libminecraftpe.so
7210000000-7210050000 r-xp 00000000 fd:02 102  /system/lib64/libEGL.so
7210100000-7210150000 r-xp 00000000 fd:02 103  /system/lib64/libGLESv2.so
7210200000-7210250000 r-xp 00000000 fd:02 104  /system/lib64/libGLESv3.so
)";
    const auto result = bo::parseProcMaps(kMaps);
    BO_EXPECT(result.read_ok);
    BO_EXPECT(result.has_minecraftpe);
    BO_EXPECT(!result.has_vulkan);
    BO_EXPECT(result.has_egl);
    BO_EXPECT(result.has_glesv2);
    BO_EXPECT(result.has_glesv3);
    BO_EXPECT(result.graphics_backend == bo::GraphicsBackend::OpenGLES);
    BO_EXPECT(result.mapped_libraries_count == 4);
}

void testDualVulkanAndGlesMaps() {
    constexpr const char* kMaps = R"(
7300000000-7300040000 r-xp 00000000 fd:02 201  /system/lib64/libvulkan.so
7300100000-7300140000 r-xp 00000000 fd:02 202  /system/lib64/libGLESv3.so
7300200000-7300240000 r-xp 00000000 fd:02 203  /system/lib64/libEGL.so
)";
    const auto result = bo::parseProcMaps(kMaps);
    BO_EXPECT(result.read_ok);
    BO_EXPECT(!result.has_minecraftpe);
    BO_EXPECT(result.has_vulkan);
    BO_EXPECT(result.has_glesv3);
    BO_EXPECT(result.has_egl);
    BO_EXPECT(result.graphics_backend == bo::GraphicsBackend::VulkanAndGLES);
}

void testModCoexistenceYieldFlags() {
    constexpr const char* kMaps = R"(
7400000000-7400040000 r-xp 00000000 fd:02 301  /system/lib64/libGLESv3.so
7401000000-7401040000 r-xp 00000000 fd:04 302  /data/user/0/org.levimc.launcher/files/mods/Sodium+/libSodiumPlus.so
7402000000-7402040000 r-xp 00000000 fd:04 303  /data/user/0/org.levimc.launcher/files/mods/BedrockTools/libBedrockTools.so
7403000000-7403040000 r-xp 00000000 fd:04 304  /data/user/0/org.levimc.launcher/files/mods/LeviOptimize/libLeviOptimize.so
)";

    // Both yield flags enabled (defaults)
    bo::CoexistenceConfig defaultCoex{};
    const auto r1 = bo::parseProcMaps(kMaps, defaultCoex);
    BO_EXPECT(r1.coexistence.sodium_plus_detected);
    BO_EXPECT(r1.coexistence.bedrock_tools_detected);
    BO_EXPECT(r1.coexistence.levi_optimize_detected);
    BO_EXPECT(r1.coexistence.yield_gles_hooks);
    BO_EXPECT(r1.coexistence.detected_mods.size() == 3);

    // Disable Sodium+ yield only -> BedrockTools still causes yield
    bo::CoexistenceConfig noSodiumYield{false, true};
    const auto r2 = bo::parseProcMaps(kMaps, noSodiumYield);
    BO_EXPECT(r2.coexistence.yield_gles_hooks);

    // Disable both yield flags -> yield_gles_hooks must be false
    bo::CoexistenceConfig noYield{false, false};
    const auto r3 = bo::parseProcMaps(kMaps, noYield);
    BO_EXPECT(r3.coexistence.sodium_plus_detected);
    BO_EXPECT(r3.coexistence.bedrock_tools_detected);
    BO_EXPECT(!r3.coexistence.yield_gles_hooks);

    // System crypto libsodium must NOT trigger Sodium+ mod detection
    constexpr const char* kSystemCryptoMaps = R"(
7400000000-7400040000 r-xp 00000000 fd:02 301  /system/lib64/libsodium.so
)";
    const auto r4 = bo::parseProcMaps(kSystemCryptoMaps, defaultCoex);
    BO_EXPECT(!r4.coexistence.sodium_plus_detected);
    BO_EXPECT(!r4.coexistence.yield_gles_hooks);
}

void testMalformedAndEmptyLinesAndDeletedSuffix() {
    constexpr const char* kMaps = R"(

not_a_valid_maps_line
7500000000-7500040000 r-xp 00000000 fd:02 401  /system/lib64/libvulkan.so (deleted)
7500040000-7500080000 rw-p 00040000 fd:02 401  /system/lib64/libvulkan.so
7500080000-7500090000 r--p 00000000 00:00 0    [vdso]
badaddr rwxp 0 0 0 /system/lib64/libGLESv3.so
)";
    const auto result = bo::parseProcMaps(kMaps);
    BO_EXPECT(result.read_ok);
    BO_EXPECT(result.has_vulkan);
    BO_EXPECT(!result.has_glesv3);
    BO_EXPECT(result.graphics_backend == bo::GraphicsBackend::Vulkan);
    // Deleted suffix stripped and deduplicated against the normal mapping
    BO_EXPECT(result.mapped_libraries_count == 1);
    BO_EXPECT(result.mapped_libraries[0] == "/system/lib64/libvulkan.so");

    const auto empty = bo::parseProcMaps("");
    BO_EXPECT(empty.read_ok);
    BO_EXPECT(empty.total_lines == 0);
    BO_EXPECT(empty.mapped_libraries_count == 0);
    BO_EXPECT(empty.graphics_backend == bo::GraphicsBackend::Unknown);
}

void testJsonReportFormattingAndAtomicWrite() {
    constexpr const char* kMaps = R"(
7600000000-7600040000 r-xp 00000000 fd:02 501  /system/lib64/libvulkan.so
7601000000-7601040000 r-xp 00000000 fd:04 502  /data/mods/Sodium+/libbedrock_sodium.so
)";
    const auto result = bo::parseProcMaps(kMaps);
    const std::string summary = bo::formatProbeSummary(result);
    BO_EXPECT(summary.find("backend=Vulkan") != std::string::npos);
    BO_EXPECT(summary.find("yield_gles_hooks=true") != std::string::npos);

    const std::string jsonStr =
        bo::formatProbeReportJson(result, "post_grace", bo::kModVersion, "client", 2);
    const auto report = nlohmann::json::parse(jsonStr);
    BO_EXPECT(report.at("mod_id") == "bedrock_optimizer");
    BO_EXPECT(report.at("mod_version") == std::string(bo::kModVersion));
    BO_EXPECT(report.at("profile") == "client");
    BO_EXPECT(report.at("stage") == "post_grace");
    BO_EXPECT(report.at("graphics").at("backend") == "Vulkan");
    BO_EXPECT(report.at("coexistence").at("sodium_plus_detected") == true);
    BO_EXPECT(report.at("coexistence").at("yield_gles_hooks") == true);
    BO_EXPECT(report.at("mapped_libraries").size() == 2);

    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto reportPath = std::filesystem::temp_directory_path() /
                            ("bo_probe_report_" + std::to_string(now) + ".json");
    BO_EXPECT(bo::writeProbeReportAtomically(reportPath, result, "post_grace", bo::kModVersion,
                                             "client"));
    BO_EXPECT(std::filesystem::exists(reportPath));

    std::ifstream in(reportPath);
    const auto diskJson = nlohmann::json::parse(in);
    BO_EXPECT(diskJson.at("graphics").at("backend") == "Vulkan");

    std::error_code ec;
    std::filesystem::remove(reportPath, ec);
}

void testLiveProcSelfMapsOnLinux() {
    const auto live = bo::probeCurrentProcessMaps();
    BO_EXPECT(live.read_ok);
    BO_EXPECT(live.total_lines > 0);
    BO_EXPECT(live.mapped_libraries_count > 0);
}

} // namespace

int main() {
    testDimensityVulkanOnlyMaps();
    testHelioG99GlesOnlyMaps();
    testDualVulkanAndGlesMaps();
    testModCoexistenceYieldFlags();
    testMalformedAndEmptyLinesAndDeletedSuffix();
    testJsonReportFormattingAndAtomicWrite();
    testLiveProcSelfMapsOnLinux();

    if (gFailures > 0) {
        std::cerr << "test_maps_probe failed with " << gFailures << " error(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "test_maps_probe passed\n";
    return EXIT_SUCCESS;
}
