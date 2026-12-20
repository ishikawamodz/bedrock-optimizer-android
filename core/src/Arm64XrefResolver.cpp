#include "bo/Arm64XrefResolver.hpp"

#include "bo/SafeMode.hpp"
#include "bo/Version.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

#include <nlohmann/json.hpp>

namespace bo {

namespace {

using OrderedJson = nlohmann::ordered_json;

constexpr uint8_t kElfClass64 = 2;
constexpr uint8_t kElfData2Lsb = 1;
constexpr uint16_t kEmAArch64 = 183;
constexpr std::size_t kElf64EhdrSize = 64;
constexpr std::size_t kElf64ShdrMinSize = 64;

constexpr std::size_t kMaxRodataVasPerAnchor = 8;
constexpr std::size_t kMinDiscoveryStringLen = 3;
constexpr std::size_t kMaxDiscoveryStringLen = 256;

[[nodiscard]] uint16_t readU16Le(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8U);
}

[[nodiscard]] uint32_t readU32Le(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8U) |
           (static_cast<uint32_t>(p[2]) << 16U) | (static_cast<uint32_t>(p[3]) << 24U);
}

[[nodiscard]] uint64_t readU64Le(const uint8_t* p) noexcept {
    return static_cast<uint64_t>(readU32Le(p)) | (static_cast<uint64_t>(readU32Le(p + 4)) << 32U);
}

[[nodiscard]] bool rangeWithin(uint64_t offset, uint64_t length, std::size_t totalSize) noexcept {
    return offset <= static_cast<uint64_t>(totalSize) &&
           length <= (static_cast<uint64_t>(totalSize) - offset);
}

[[nodiscard]] std::string formatHexU64(uint64_t value) {
    std::ostringstream oss;
    oss << "0x" << std::hex << std::nouppercase << value;
    return oss.str();
}

[[nodiscard]] std::string bytesToHex(const uint8_t* bytes, std::size_t count) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(count * 2);
    for (std::size_t i = 0; i < count; ++i) {
        out.push_back(kHex[(bytes[i] >> 4U) & 0x0FU]);
        out.push_back(kHex[bytes[i] & 0x0FU]);
    }
    return out;
}

[[nodiscard]] int64_t signExtend21(uint32_t imm21) noexcept {
    int64_t value = static_cast<int64_t>(imm21 & 0x1FFFFFU);
    if ((imm21 & (1U << 20U)) != 0U) {
        value |= ~static_cast<int64_t>(0x1FFFFFU);
    }
    return value;
}

[[nodiscard]] bool isPrintableAscii(uint8_t ch) noexcept {
    return ch >= 0x20U && ch <= 0x7EU;
}

// -----------------------------------------------------------------------------
// AArch64 instruction classifiers
// -----------------------------------------------------------------------------
[[nodiscard]] bool isAdrp(uint32_t insn) noexcept {
    return (insn & 0x9F000000U) == 0x90000000U;
}

[[nodiscard]] bool isAdr(uint32_t insn) noexcept {
    return (insn & 0x9F000000U) == 0x10000000U;
}

[[nodiscard]] bool isAddImm64(uint32_t insn) noexcept {
    return (insn & 0xFF800000U) == 0x91000000U;
}

[[nodiscard]] bool isPacOrBtiEntry(uint32_t insn) noexcept {
    // PACIASP, PACIBSP, BTI C, BTI JC
    return insn == 0xD503233FU || insn == 0xD503237FU || insn == 0xD503245FU ||
           insn == 0xD50324DFU;
}

[[nodiscard]] bool isSubSpImm64(uint32_t insn) noexcept {
    // SUB SP, SP, #imm12{, LSL #12}: sf=1 op=1 S=0 100010 sh imm12 Rn=31 Rd=31
    return (insn & 0xFF8003FFU) == 0xD10003FFU;
}

[[nodiscard]] bool isStpFpLrSp(uint32_t insn, bool& isPreIndex) noexcept {
    // 64-bit STP X29, X30, [SP, #imm7*8] (signed offset) or [SP, #imm7*8]! (pre-index)
    const uint32_t rt = insn & 0x1FU;
    const uint32_t rn = (insn >> 5U) & 0x1FU;
    const uint32_t rt2 = (insn >> 10U) & 0x1FU;
    if (rt != 29U || rt2 != 30U || rn != 31U) {
        return false;
    }
    const uint32_t op = insn & 0xFFC00000U;
    if (op == 0xA9800000U) {
        isPreIndex = true;
        return true;
    }
    if (op == 0xA9000000U) {
        isPreIndex = false;
        return true;
    }
    return false;
}

[[nodiscard]] bool isStpCalleeSpPreIndex(uint32_t insn) noexcept {
    // 64-bit pre-index STP Xt1, Xt2, [SP, #-imm]! pushing callee-saved regs X19..X30
    if ((insn & 0xFFC00000U) != 0xA9800000U) {
        return false;
    }
    const uint32_t rt = insn & 0x1FU;
    const uint32_t rn = (insn >> 5U) & 0x1FU;
    const uint32_t rt2 = (insn >> 10U) & 0x1FU;
    const uint32_t imm7 = (insn >> 15U) & 0x7FU;
    const bool negativeOffset = (imm7 & 0x40U) != 0U;
    return rn == 31U && negativeOffset && rt >= 19U && rt <= 29U && rt2 >= 19U && rt2 <= 30U;
}

[[nodiscard]] bool isFunctionBarrier(uint32_t insn) noexcept {
    if (insn == 0x00000000U) {
        return true;
    }
    // RET (Xn), RETAA, RETAB
    if ((insn & 0xFFFFFC1FU) == 0xD65F0000U || insn == 0xD65F0BFFU || insn == 0xD65F0FFFU) {
        return true;
    }
    // BRK #imm16
    if ((insn & 0xFFE0001FU) == 0xD4200000U) {
        return true;
    }
    return false;
}

struct PendingAdrp {
    bool valid = false;
    uint64_t page = 0;
    std::size_t insnIndex = 0;
};

void clearAllPending(std::array<PendingAdrp, 31>& pending) noexcept {
    for (auto& entry : pending) {
        entry.valid = false;
    }
}

void invalidateReg(std::array<PendingAdrp, 31>& pending, uint32_t reg) noexcept {
    if (reg < 31U) {
        pending[reg].valid = false;
    }
}

// Conservative register clobber invalidator for intervening instructions inside
// the ADRP+ADD window. Prevents stale register reuse from producing false xrefs.
void applyRegisterClobber(uint32_t insn, std::array<PendingAdrp, 31>& pending) noexcept {
    // Function calls (BL, BLR, BLRAA/BLRAB) clobber caller-saved X0..X18 and X30.
    if ((insn & 0xFC000000U) == 0x94000000U || // BL
        (insn & 0xFFFFFC1FU) == 0xD63F0000U || // BLR
        (insn & 0xFEFFF800U) == 0xD63F0800U) { // BLRAA / BLRAB / BLRAAZ / BLRABZ
        for (uint32_t r = 0; r <= 18U; ++r) {
            pending[r].valid = false;
        }
        pending[30].valid = false;
        return;
    }

    // Control-flow / entry barriers reset all pending ADRP state.
    if ((insn & 0xFC000000U) == 0x14000000U || // B
        (insn & 0xFFFFFC1FU) == 0xD61F0000U || // BR
        isFunctionBarrier(insn) || isPacOrBtiEntry(insn)) {
        clearAllPending(pending);
        return;
    }

    // Data Processing - Immediate (ADR, ADRP, ADD/SUB imm, logical imm, MOVZ/N/K, BFM, EXTR).
    if ((insn & 0x1C000000U) == 0x10000000U) {
        invalidateReg(pending, insn & 0x1FU);
        return;
    }

    // Data Processing - Register (ORR/MOV, ADD/SUB reg, CSEL, shifts, MADD/SDIV/UDIV, etc.).
    if ((insn & 0x0E000000U) == 0x0A000000U) {
        invalidateReg(pending, insn & 0x1FU);
        return;
    }

    // Load/Store Pair (STP / LDP / LDPSW):
    // bit 26 == 0 -> GPR pair; bit 22 == 1 -> load (writes Rt and Rt2);
    // bits [24:23] == 01 or 11 -> post/pre-index (writes Rn).
    if ((insn & 0x3A000000U) == 0x28000000U) {
        const bool isSimd = ((insn >> 26U) & 0x1U) != 0U;
        const bool isLoad = ((insn >> 22U) & 0x1U) != 0U;
        const uint32_t mode = (insn >> 23U) & 0x3U;
        if (!isSimd && isLoad) {
            invalidateReg(pending, insn & 0x1FU);
            invalidateReg(pending, (insn >> 10U) & 0x1FU);
        }
        if (mode == 1U || mode == 3U) {
            invalidateReg(pending, (insn >> 5U) & 0x1FU);
        }
        return;
    }

    // Load Register (literal): LDR Wt/Xt/SW (non-SIMD)
    if ((insn & 0x3F000000U) == 0x18000000U) {
        const uint32_t opc = (insn >> 30U) & 0x3U;
        if (opc != 3U) { // opc == 3 is PRFM
            invalidateReg(pending, insn & 0x1FU);
        }
        return;
    }

    // Load/Store Register (unsigned offset, unscaled, pre/post-index, register offset).
    if ((insn & 0x3B000000U) == 0x39000000U || (insn & 0x3B000000U) == 0x38000000U) {
        const bool isSimd = ((insn >> 26U) & 0x1U) != 0U;
        const uint32_t size = (insn >> 30U) & 0x3U;
        const uint32_t opc = (insn >> 22U) & 0x3U;
        const bool isPrfm = (size == 3U && opc == 2U);
        if (!isSimd && opc != 0U && !isPrfm) {
            invalidateReg(pending, insn & 0x1FU);
        }
        // Pre/post-index addressing writes back Rn.
        if ((insn & 0x3B200400U) == 0x38000400U) {
            invalidateReg(pending, (insn >> 5U) & 0x1FU);
        }
        return;
    }

    // Load/Store Exclusive / Atomic (LDAXR/LDXR/CAS/LDADD/SWP):
    if ((insn & 0x3F000000U) == 0x08000000U) {
        invalidateReg(pending, insn & 0x1FU);
        invalidateReg(pending, (insn >> 16U) & 0x1FU);
        return;
    }
}

struct PrologueMatch {
    uint64_t functionRva = 0;
    std::string kind{"unknown"};
    std::string hexBytes{};
};

PrologueMatch findEnclosingPrologue(const uint8_t* textBytes,
                                    std::size_t textSize,
                                    uint64_t textVaddr,
                                    std::size_t xrefInsnIdx) {
    PrologueMatch result{};
    const std::size_t minIdx =
        (xrefInsnIdx > kMaxPrologueBackwalkInstructions)
            ? (xrefInsnIdx - kMaxPrologueBackwalkInstructions)
            : 0;

    auto readInsn = [&](std::size_t idx) noexcept -> uint32_t {
        return readU32Le(textBytes + idx * 4U);
    };

    auto finalizeAt = [&](std::size_t entryIdx, const char* kind) -> PrologueMatch {
        PrologueMatch out{};
        const std::size_t byteOffset = entryIdx * 4U;
        out.functionRva = textVaddr + static_cast<uint64_t>(byteOffset);
        out.kind = kind;
        const std::size_t dumpLen = std::min<std::size_t>(kPrologueDumpBytes, textSize - byteOffset);
        out.hexBytes = bytesToHex(textBytes + byteOffset, dumpLen);
        return out;
    };

    for (std::size_t i = xrefInsnIdx; /* checked below */; --i) {
        const uint32_t insn = readInsn(i);

        if (i < xrefInsnIdx && isFunctionBarrier(insn)) {
            break;
        }

        if (isPacOrBtiEntry(insn)) {
            const char* kind = (insn == 0xD503233FU || insn == 0xD503237FU) ? "paciasp" : "bti_c";
            return finalizeAt(i, kind);
        }

        bool isPreIndex = false;
        const bool isFpLr = isStpFpLrSp(insn, isPreIndex);
        const bool isSubSp = isSubSpImm64(insn);
        const bool isCalleePush = isStpCalleeSpPreIndex(insn);

        if (isSubSp || isFpLr || isCalleePush) {
            std::size_t entryIdx = i;
            const char* kind = isSubSp ? "sub_sp" : (isFpLr ? "stp_fp_lr" : "stp_callee");

            // Peek up to 2 instructions back for preceding SUB SP or PACIASP/BTI C.
            for (int step = 0; step < 2 && entryIdx > minIdx; ++step) {
                const uint32_t prev = readInsn(entryIdx - 1U);
                if (isFunctionBarrier(prev)) {
                    break;
                }
                if (isPacOrBtiEntry(prev)) {
                    --entryIdx;
                    kind = (prev == 0xD503233FU || prev == 0xD503237FU) ? "paciasp" : "bti_c";
                    break;
                }
                if (isSubSpImm64(prev)) {
                    --entryIdx;
                    kind = "sub_sp";
                } else if (isStpCalleeSpPreIndex(prev)) {
                    --entryIdx;
                    kind = "stp_callee";
                } else {
                    break;
                }
            }
            return finalizeAt(entryIdx, kind);
        }

        if (i == minIdx) {
            break;
        }
    }

    return result;
}

} // namespace

std::vector<AnchorSpec> defaultBedrockAnchorSpecs() {
    return {
        {"level_tick", "Level::tick"},
        {"level_tick_entities", "Level::tickEntities"},
        {"server_network_handler", "ServerNetworkHandler"},
        {"cmd_setmaxplayers", "setmaxplayers"},
        {"actor_render_dispatcher", "ActorRenderDispatcher"},
        {"block_actor_render_dispatcher", "BlockActorRenderDispatcher"},
        {"particle_engine", "ParticleEngine"},
        {"client_instance", "ClientInstance"},
    };
}

std::vector<std::string> defaultBedrockDiscoveryKeywords() {
    return {
        "Level::tick",
        "ServerNetworkHandler",
        "setmaxplayers",
        "ActorRender",
        "BlockActorRender",
        "Particle",
        "ClientInstance",
    };
}

EngineProbeReport analyzeArm64ElfBuffer(const uint8_t* data,
                                        std::size_t size,
                                        std::string_view libraryPath,
                                        const std::vector<AnchorSpec>& anchors,
                                        const std::vector<std::string>& keywords) {
    const auto startTime = std::chrono::steady_clock::now();

    EngineProbeReport report{};
    report.library_path = std::string(libraryPath);
    report.file_size = static_cast<uint64_t>(size);

    auto finishTimer = [&]() {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - startTime);
        report.elapsed_ms = std::max<int64_t>(0, elapsed.count());
    };

    if (data == nullptr || size < kElf64EhdrSize) {
        report.error = "Input buffer is null or smaller than ELF64 header";
        finishTimer();
        return report;
    }

    // Validate ELF64 little-endian AArch64 header.
    if (data[0] != 0x7FU || data[1] != 'E' || data[2] != 'L' || data[3] != 'F') {
        report.error = "Invalid ELF magic";
        finishTimer();
        return report;
    }
    if (data[4] != kElfClass64 || data[5] != kElfData2Lsb) {
        report.error = "Unsupported ELF class or endianness (expected ELF64 little-endian)";
        finishTimer();
        return report;
    }
    const uint16_t machine = readU16Le(data + 18);
    if (machine != kEmAArch64) {
        report.error = "Unsupported ELF machine (expected EM_AARCH64=183)";
        finishTimer();
        return report;
    }
    report.is_elf64_aarch64 = true;

    const uint64_t shoff = readU64Le(data + 40);
    const uint16_t shentsize = readU16Le(data + 58);
    const uint16_t shnum = readU16Le(data + 60);
    const uint16_t shstrndx = readU16Le(data + 62);

    if (shoff == 0 || shnum == 0 || shentsize < kElf64ShdrMinSize || shstrndx >= shnum) {
        report.error = "Invalid or missing ELF64 section header table";
        finishTimer();
        return report;
    }

    const uint64_t shTableBytes = static_cast<uint64_t>(shnum) * static_cast<uint64_t>(shentsize);
    if (!rangeWithin(shoff, shTableBytes, size)) {
        report.error = "ELF64 section header table extends past end of buffer";
        finishTimer();
        return report;
    }

    const uint64_t shstrHdrOff =
        shoff + static_cast<uint64_t>(shstrndx) * static_cast<uint64_t>(shentsize);
    const uint64_t shstrDataOff = readU64Le(data + shstrHdrOff + 24);
    const uint64_t shstrDataSize = readU64Le(data + shstrHdrOff + 32);
    if (!rangeWithin(shstrDataOff, shstrDataSize, size)) {
        report.error = "ELF64 .shstrtab extends past end of buffer";
        finishTimer();
        return report;
    }

    // Parse section headers cleanly with strict bounds checks.
    for (uint16_t i = 0; i < shnum; ++i) {
        const uint64_t hdrOff = shoff + static_cast<uint64_t>(i) * static_cast<uint64_t>(shentsize);
        const uint32_t nameOff = readU32Le(data + hdrOff + 0);
        const uint64_t shAddr = readU64Le(data + hdrOff + 16);
        const uint64_t shOffset = readU64Le(data + hdrOff + 24);
        const uint64_t shSize = readU64Le(data + hdrOff + 32);
        const uint64_t shEntSize = readU64Le(data + hdrOff + 56);

        if (nameOff >= shstrDataSize) {
            continue;
        }
        const char* nameStart = reinterpret_cast<const char*>(data + shstrDataOff + nameOff);
        const std::size_t maxNameLen = static_cast<std::size_t>(shstrDataSize - nameOff);
        const std::size_t nameLen = strnlen(nameStart, maxNameLen);
        const std::string_view sectName(nameStart, nameLen);

        if (!rangeWithin(shOffset, shSize, size)) {
            continue;
        }

        if (sectName == ".text") {
            report.text_section = ElfSectionInfo{true, shOffset, shSize, shAddr};
        } else if (sectName == ".rodata") {
            report.rodata_section = ElfSectionInfo{true, shOffset, shSize, shAddr};
        } else if (sectName == ".eh_frame") {
            report.has_eh_frame = true;
            report.eh_frame_section = ElfSectionInfo{true, shOffset, shSize, shAddr};
        } else if (sectName == ".dynsym") {
            report.has_dynsym = true;
            if (shEntSize > 0) {
                report.dynsym_count = shSize / shEntSize;
            }
        }
    }

    if (!report.text_section.found || !report.rodata_section.found) {
        report.error = "Required ELF sections (.text and .rodata) not found";
        finishTimer();
        return report;
    }

    const uint8_t* rodataBytes = data + report.rodata_section.offset;
    const std::size_t rodataSize = static_cast<std::size_t>(report.rodata_section.size);
    const uint64_t rodataVaddr = report.rodata_section.vaddr;

    // Prepare anchor resolution records and exact-match lookup table.
    report.anchors.reserve(anchors.size());
    std::unordered_map<std::string_view, std::vector<std::size_t>> literalToAnchorIndices;
    for (std::size_t i = 0; i < anchors.size(); ++i) {
        AnchorResolution res{};
        res.name = anchors[i].name;
        res.literal = anchors[i].literal;
        res.status = "not_found_in_rodata";
        report.anchors.push_back(std::move(res));
        if (!anchors[i].literal.empty()) {
            literalToAnchorIndices[report.anchors.back().literal].push_back(i);
        }
    }

    // Prepare bounded keyword discovery state.
    report.keyword_discovery.reserve(keywords.size());
    std::vector<std::unordered_set<std::string>> seenKeywordStrings(keywords.size());
    for (const auto& kw : keywords) {
        KeywordDiscoveryResult kd{};
        kd.keyword = kw;
        report.keyword_discovery.push_back(std::move(kd));
    }

    // Single linear scan over .rodata NUL-terminated C-strings: resolves exact anchor
    // string VAs AND performs bounded keyword discovery in one pass.
    std::unordered_map<uint64_t, std::vector<std::size_t>> targetVaToAnchors;
    std::unordered_set<uint64_t> targetPages;

    std::size_t pos = 0;
    while (pos < rodataSize) {
        // Skip NUL / non-printable bytes.
        while (pos < rodataSize && !isPrintableAscii(rodataBytes[pos])) {
            ++pos;
        }
        if (pos >= rodataSize) {
            break;
        }
        const std::size_t start = pos;
        while (pos < rodataSize && isPrintableAscii(rodataBytes[pos])) {
            ++pos;
        }
        // Require proper NUL-terminated C-string boundary.
        const bool startBoundaryOk = (start == 0 || rodataBytes[start - 1] == 0);
        const bool endBoundaryOk = (pos < rodataSize && rodataBytes[pos] == 0);
        if (!startBoundaryOk || !endBoundaryOk) {
            continue;
        }

        const std::size_t len = pos - start;
        const std::string_view str(reinterpret_cast<const char*>(rodataBytes + start), len);
        const uint64_t va = rodataVaddr + static_cast<uint64_t>(start);

        // 1. Exact anchor literal check.
        const auto anchorIt = literalToAnchorIndices.find(str);
        if (anchorIt != literalToAnchorIndices.end()) {
            for (const std::size_t idx : anchorIt->second) {
                auto& res = report.anchors[idx];
                if (res.rodata_vas.size() < kMaxRodataVasPerAnchor) {
                    res.rodata_vas.push_back(va);
                    res.status = "rodata_only_no_direct_text_xref";
                    targetVaToAnchors[va].push_back(idx);
                    targetPages.insert(va & ~0xFFFULL);
                }
            }
        }

        // 2. Bounded keyword discovery check.
        if (len >= kMinDiscoveryStringLen && len <= kMaxDiscoveryStringLen) {
            for (std::size_t k = 0; k < keywords.size(); ++k) {
                if (keywords[k].empty() ||
                    report.keyword_discovery[k].matches.size() >= kMaxDiscoveryStringsPerKeyword) {
                    continue;
                }
                if (str.find(keywords[k]) != std::string_view::npos) {
                    std::string owned(str);
                    if (seenKeywordStrings[k].insert(owned).second) {
                        report.keyword_discovery[k].matches.push_back(
                            DiscoveredRodataString{va, std::move(owned)});
                    }
                }
            }
        }
    }

    // Build sorted vector of target pages for fast cache-friendly membership checks.
    std::vector<uint64_t> sortedTargetPages(targetPages.begin(), targetPages.end());
    std::sort(sortedTargetPages.begin(), sortedTargetPages.end());

    // If any target VA is exact 4 KB page-aligned, track its min/max so an
    // ADRP + ADD(..., LSL #12) (sh=1) sequence can also be matched accurately.
    bool hasPageAlignedTarget = false;
    uint64_t minPageAlignedTarget = UINT64_MAX;
    uint64_t maxPageAlignedTarget = 0;
    for (const auto& [va, _] : targetVaToAnchors) {
        if ((va & 0xFFFULL) == 0ULL) {
            hasPageAlignedTarget = true;
            minPageAlignedTarget = std::min(minPageAlignedTarget, va);
            maxPageAlignedTarget = std::max(maxPageAlignedTarget, va);
        }
    }

    // Single-pass linear scan over .text for ADRP+ADD and ADR xrefs.
    const uint8_t* textBytes = data + report.text_section.offset;
    const std::size_t textSize = static_cast<std::size_t>(report.text_section.size);
    const uint64_t textVaddr = report.text_section.vaddr;
    const std::size_t insnCount = textSize / 4U;

    if (!targetVaToAnchors.empty() && insnCount > 0) {
        std::array<PendingAdrp, 31> pending{};

        auto recordMatch = [&](uint64_t xrefPc, uint64_t targetVa, std::size_t insnIdx,
                               const char* kind) {
            const auto it = targetVaToAnchors.find(targetVa);
            if (it == targetVaToAnchors.end()) {
                return;
            }
            bool anyAnchorNeedsXref = false;
            for (const std::size_t anchorIdx : it->second) {
                if (report.anchors[anchorIdx].xrefs.size() < kMaxXrefsPerAnchor) {
                    anyAnchorNeedsXref = true;
                    break;
                }
            }
            if (!anyAnchorNeedsXref) {
                return;
            }

            const PrologueMatch prologue =
                findEnclosingPrologue(textBytes, textSize, textVaddr, insnIdx);

            for (const std::size_t anchorIdx : it->second) {
                auto& anchor = report.anchors[anchorIdx];
                if (anchor.xrefs.size() >= kMaxXrefsPerAnchor) {
                    continue;
                }
                AnchorXref xref{};
                xref.xref_rva = xrefPc;
                xref.target_va = targetVa;
                xref.instruction_kind = kind;
                xref.function_rva = prologue.functionRva;
                xref.prologue_kind = prologue.kind;
                xref.prologue_hex = prologue.hexBytes;
                anchor.xrefs.push_back(std::move(xref));
                anchor.status = "resolved";
            }
        };

        for (std::size_t i = 0; i < insnCount; ++i) {
            const uint32_t insn = readU32Le(textBytes + i * 4U);
            const uint64_t pc = textVaddr + static_cast<uint64_t>(i) * 4ULL;

            if (isAdrp(insn)) {
                const uint32_t rd = insn & 0x1FU;
                if (rd < 31U) {
                    const uint32_t immlo = (insn >> 29U) & 0x3U;
                    const uint32_t immhi = (insn >> 5U) & 0x7FFFFU;
                    const int64_t signedPages = signExtend21((immhi << 2U) | immlo);
                    const uint64_t pcPage = pc & ~0xFFFULL;
                    const uint64_t targetPage =
                        static_cast<uint64_t>(static_cast<int64_t>(pcPage) + (signedPages << 12));

                    const bool exactPageMatch = std::binary_search(
                        sortedTargetPages.begin(), sortedTargetPages.end(), targetPage);
                    const bool shiftedPageReachable =
                        hasPageAlignedTarget && targetPage <= maxPageAlignedTarget &&
                        (maxPageAlignedTarget - targetPage) <= 0xFFF000ULL &&
                        (targetPage + 0xFFF000ULL) >= minPageAlignedTarget;

                    if (exactPageMatch || shiftedPageReachable) {
                        pending[rd] = PendingAdrp{true, targetPage, i};
                    } else {
                        // Intervening ADRP to a non-target page overwrites Xd!
                        pending[rd].valid = false;
                    }
                }
                continue;
            }

            if (isAddImm64(insn)) {
                const uint32_t rn = (insn >> 5U) & 0x1FU;
                const uint32_t rd = insn & 0x1FU;
                if (rn < 31U && pending[rn].valid) {
                    const std::size_t dist = i - pending[rn].insnIndex;
                    if (dist > 0 && dist <= kAdrpAddWindowInstructions) {
                        const uint32_t sh = (insn >> 22U) & 0x1U;
                        const uint32_t imm12 = (insn >> 10U) & 0xFFFU;
                        const uint64_t addImm = static_cast<uint64_t>(imm12) << (sh ? 12U : 0U);
                        const uint64_t candidateVa = pending[rn].page + addImm;
                        recordMatch(pc, candidateVa, i, "adrp+add");
                    } else if (dist > kAdrpAddWindowInstructions) {
                        pending[rn].valid = false;
                    }
                }
                // ADD writes to Rd -> invalidate any pending ADRP in Rd.
                invalidateReg(pending, rd);
                continue;
            }

            if (isAdr(insn)) {
                const uint32_t rd = insn & 0x1FU;
                if (rd < 31U) {
                    const uint32_t immlo = (insn >> 29U) & 0x3U;
                    const uint32_t immhi = (insn >> 5U) & 0x7FFFFU;
                    const int64_t signedOff = signExtend21((immhi << 2U) | immlo);
                    const uint64_t candidateVa =
                        static_cast<uint64_t>(static_cast<int64_t>(pc) + signedOff);
                    recordMatch(pc, candidateVa, i, "adr");
                    pending[rd].valid = false;
                }
                continue;
            }

            applyRegisterClobber(insn, pending);
        }
    }

    report.ok = true;
    finishTimer();
    return report;
}

std::string formatEngineProbeJson(const EngineProbeReport& report,
                                  std::string_view modVersion,
                                  int indent) {
    std::size_t resolvedAnchors = 0;
    std::size_t rodataOnlyAnchors = 0;
    std::size_t totalXrefs = 0;

    OrderedJson anchorsJson = OrderedJson::array();
    for (const auto& anchor : report.anchors) {
        if (anchor.status == "resolved") {
            ++resolvedAnchors;
        } else if (anchor.status == "rodata_only_no_direct_text_xref") {
            ++rodataOnlyAnchors;
        }
        totalXrefs += anchor.xrefs.size();

        OrderedJson vasJson = OrderedJson::array();
        for (const uint64_t va : anchor.rodata_vas) {
            vasJson.push_back(formatHexU64(va));
        }

        OrderedJson xrefsJson = OrderedJson::array();
        for (const auto& xref : anchor.xrefs) {
            xrefsJson.push_back(OrderedJson{
                {"xref_rva", formatHexU64(xref.xref_rva)},
                {"target_va", formatHexU64(xref.target_va)},
                {"instruction_kind", xref.instruction_kind},
                {"function_rva", formatHexU64(xref.function_rva)},
                {"prologue_kind", xref.prologue_kind},
                {"prologue_hex", xref.prologue_hex},
            });
        }

        anchorsJson.push_back(OrderedJson{
            {"name", anchor.name},
            {"literal", anchor.literal},
            {"status", anchor.status},
            {"rodata_vas", std::move(vasJson)},
            {"xrefs", std::move(xrefsJson)},
        });
    }

    OrderedJson discoveryJson = OrderedJson::array();
    for (const auto& entry : report.keyword_discovery) {
        OrderedJson matchesJson = OrderedJson::array();
        for (const auto& match : entry.matches) {
            matchesJson.push_back(OrderedJson{
                {"va", formatHexU64(match.va)},
                {"value", match.value},
            });
        }
        discoveryJson.push_back(OrderedJson{
            {"keyword", entry.keyword},
            {"match_count", entry.matches.size()},
            {"matches", std::move(matchesJson)},
        });
    }

    auto sectionJson = [](const ElfSectionInfo& sect) -> OrderedJson {
        return OrderedJson{
            {"found", sect.found},
            {"offset", formatHexU64(sect.offset)},
            {"size", sect.size},
            {"vaddr", formatHexU64(sect.vaddr)},
        };
    };

    const OrderedJson root{
        {"mod_id", std::string(kModId)},
        {"mod_version", std::string(modVersion)},
        {"read_only_probe", true},
        {"ok", report.ok},
        {"error", report.error},
        {"library_path", report.library_path},
        {"file_size", report.file_size},
        {"elapsed_ms", report.elapsed_ms},
        {"elf",
         OrderedJson{
             {"is_elf64_aarch64", report.is_elf64_aarch64},
             {"has_eh_frame", report.has_eh_frame},
             {"has_dynsym", report.has_dynsym},
             {"dynsym_count", report.dynsym_count},
             {"text", sectionJson(report.text_section)},
             {"rodata", sectionJson(report.rodata_section)},
             {"eh_frame", sectionJson(report.eh_frame_section)},
         }},
        {"summary",
         OrderedJson{
             {"total_anchors", report.anchors.size()},
             {"resolved_anchors", resolvedAnchors},
             {"rodata_only_anchors", rodataOnlyAnchors},
             {"total_xrefs", totalXrefs},
         }},
        {"anchors", std::move(anchorsJson)},
        {"keyword_discovery", std::move(discoveryJson)},
    };
    return root.dump(indent) + "\n";
}

bool writeEngineProbeAtomically(const std::filesystem::path& outputPath,
                                const EngineProbeReport& report,
                                std::string_view modVersion) {
    return writeFileAtomically(outputPath, formatEngineProbeJson(report, modVersion, 2));
}

} // namespace bo
