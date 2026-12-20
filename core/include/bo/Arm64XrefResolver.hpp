#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace bo {

inline constexpr std::size_t kMaxXrefsPerAnchor = 16;
inline constexpr std::size_t kMaxDiscoveryStringsPerKeyword = 24;
inline constexpr std::size_t kAdrpAddWindowInstructions = 8;
inline constexpr std::size_t kMaxPrologueBackwalkInstructions = 4096;
inline constexpr std::size_t kPrologueDumpBytes = 32;

struct AnchorSpec {
    std::string name;
    std::string literal;
};

struct AnchorXref {
    uint64_t xref_rva = 0;
    uint64_t target_va = 0;
    std::string instruction_kind{}; // "adrp+add" or "adr"
    uint64_t function_rva = 0;
    std::string prologue_kind{};
    std::string prologue_hex{};
};

struct AnchorResolution {
    std::string name;
    std::string literal;
    // "resolved", "rodata_only_no_direct_text_xref", or "not_found_in_rodata"
    std::string status{};
    std::vector<uint64_t> rodata_vas{};
    std::vector<AnchorXref> xrefs{};
};

struct DiscoveredRodataString {
    uint64_t va = 0;
    std::string value{};
};

struct KeywordDiscoveryResult {
    std::string keyword;
    std::vector<DiscoveredRodataString> matches{};
};

struct ElfSectionInfo {
    bool found = false;
    uint64_t offset = 0;
    uint64_t size = 0;
    uint64_t vaddr = 0;
};

struct EngineProbeReport {
    bool ok = false;
    std::string error{};
    std::string library_path{};
    uint64_t file_size = 0;
    bool is_elf64_aarch64 = false;
    bool has_eh_frame = false;
    bool has_dynsym = false;
    uint64_t dynsym_count = 0;
    ElfSectionInfo text_section{};
    ElfSectionInfo rodata_section{};
    ElfSectionInfo eh_frame_section{};
    int64_t elapsed_ms = 0;
    std::vector<AnchorResolution> anchors{};
    std::vector<KeywordDiscoveryResult> keyword_discovery{};
};

[[nodiscard]] std::vector<AnchorSpec> defaultBedrockAnchorSpecs();

[[nodiscard]] std::vector<std::string> defaultBedrockDiscoveryKeywords();

// Strictly read-only, single-pass ELF64 AArch64 .rodata/.text ADRP+ADD & ADR xref analyzer.
// Safe on arbitrary/truncated/corrupt buffers; zero hardcoded game offsets or hooks.
[[nodiscard]] EngineProbeReport
analyzeArm64ElfBuffer(const uint8_t* data,
                      std::size_t size,
                      std::string_view libraryPath = {},
                      const std::vector<AnchorSpec>& anchors = defaultBedrockAnchorSpecs(),
                      const std::vector<std::string>& keywords = defaultBedrockDiscoveryKeywords());

[[nodiscard]] std::string formatEngineProbeJson(const EngineProbeReport& report,
                                                std::string_view modVersion,
                                                int indent = 2);

[[nodiscard]] bool writeEngineProbeAtomically(const std::filesystem::path& outputPath,
                                              const EngineProbeReport& report,
                                              std::string_view modVersion);

} // namespace bo
