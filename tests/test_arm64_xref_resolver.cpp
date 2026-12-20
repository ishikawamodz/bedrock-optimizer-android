#include "bo/Arm64XrefResolver.hpp"
#include "bo/Version.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace {

int gFailures = 0;

void expect(bool condition, const char* expr, int line) {
    if (!condition) {
        std::cerr << "FAIL [test_arm64_xref_resolver.cpp:" << line << "]: " << expr << '\n';
        ++gFailures;
    }
}

#define BO_EXPECT(expr) expect((expr), #expr, __LINE__)

void writeU16Le(std::vector<uint8_t>& buf, std::size_t off, uint16_t v) {
    buf[off + 0] = static_cast<uint8_t>(v & 0xFFU);
    buf[off + 1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
}

void writeU32Le(std::vector<uint8_t>& buf, std::size_t off, uint32_t v) {
    buf[off + 0] = static_cast<uint8_t>(v & 0xFFU);
    buf[off + 1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    buf[off + 2] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    buf[off + 3] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
}

void writeU64Le(std::vector<uint8_t>& buf, std::size_t off, uint64_t v) {
    writeU32Le(buf, off, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
    writeU32Le(buf, off + 4, static_cast<uint32_t>((v >> 32U) & 0xFFFFFFFFULL));
}

void appendInsn(std::vector<uint8_t>& code, uint32_t insn) {
    const std::size_t off = code.size();
    code.resize(off + 4);
    writeU32Le(code, off, insn);
}

// AArch64 encoders for synthetic ELF tests
uint32_t encodeAdrp(uint32_t rd, uint64_t pc, uint64_t targetPage) {
    const int64_t pageDelta =
        (static_cast<int64_t>(targetPage & ~0xFFFULL) - static_cast<int64_t>(pc & ~0xFFFULL)) >> 12;
    const uint32_t imm21 = static_cast<uint32_t>(pageDelta) & 0x1FFFFFU;
    const uint32_t immlo = imm21 & 0x3U;
    const uint32_t immhi = (imm21 >> 2U) & 0x7FFFFU;
    return 0x90000000U | (immlo << 29U) | (immhi << 5U) | (rd & 0x1FU);
}

uint32_t encodeAdr(uint32_t rd, uint64_t pc, uint64_t targetVa) {
    const int64_t byteDelta = static_cast<int64_t>(targetVa) - static_cast<int64_t>(pc);
    const uint32_t imm21 = static_cast<uint32_t>(byteDelta) & 0x1FFFFFU;
    const uint32_t immlo = imm21 & 0x3U;
    const uint32_t immhi = (imm21 >> 2U) & 0x7FFFFU;
    return 0x10000000U | (immlo << 29U) | (immhi << 5U) | (rd & 0x1FU);
}

uint32_t encodeAddImm64(uint32_t rd, uint32_t rn, uint32_t imm12, bool sh12 = false) {
    return 0x91000000U | (sh12 ? (1U << 22U) : 0U) | ((imm12 & 0xFFFU) << 10U) |
           ((rn & 0x1FU) << 5U) | (rd & 0x1FU);
}

uint32_t encodeSubSpImm64(uint32_t imm12) {
    return 0xD10003FFU | ((imm12 & 0xFFFU) << 10U);
}

uint32_t encodeStpFpLrPreIndex(int32_t byteOffset) {
    const uint32_t imm7 = static_cast<uint32_t>(byteOffset / 8) & 0x7FU;
    return 0xA9807BFDU | (imm7 << 15U);
}

uint32_t encodeMovReg64(uint32_t rd, uint32_t rm) {
    // ORR Xd, XZR, Xm
    return 0xAA0003E0U | ((rm & 0x1FU) << 16U) | (rd & 0x1FU);
}

uint32_t encodeLdrUnsigned64(uint32_t rt, uint32_t rn, uint32_t immScaled = 0) {
    return 0xF9400000U | ((immScaled & 0xFFFU) << 10U) | ((rn & 0x1FU) << 5U) | (rt & 0x1FU);
}

uint32_t encodeStrUnsigned64(uint32_t rt, uint32_t rn, uint32_t immScaled = 0) {
    return 0xF9000000U | ((immScaled & 0xFFFU) << 10U) | ((rn & 0x1FU) << 5U) | (rt & 0x1FU);
}

uint32_t encodeBl(int32_t insnDelta) {
    return 0x94000000U | (static_cast<uint32_t>(insnDelta) & 0x03FFFFFFU);
}

constexpr uint32_t kInsnPaciasp = 0xD503233FU;
constexpr uint32_t kInsnRet = 0xD65F03C0U;
constexpr uint32_t kInsnNop = 0xD503201FU;

struct SyntheticSection {
    std::string name;
    uint64_t vaddr = 0;
    uint64_t entsize = 0;
    std::vector<uint8_t> data{};
};

std::vector<uint8_t> buildSyntheticElf64AArch64(const std::vector<SyntheticSection>& sections) {
    // Section 0 = SHT_NULL, Sections 1..N = user sections, Section N+1 = .shstrtab
    std::vector<uint8_t> shstrtab;
    shstrtab.push_back(0);
    std::vector<uint32_t> nameOffsets;
    nameOffsets.reserve(sections.size() + 1);
    for (const auto& s : sections) {
        nameOffsets.push_back(static_cast<uint32_t>(shstrtab.size()));
        shstrtab.insert(shstrtab.end(), s.name.begin(), s.name.end());
        shstrtab.push_back(0);
    }
    const uint32_t shstrNameOff = static_cast<uint32_t>(shstrtab.size());
    const std::string shstrName = ".shstrtab";
    shstrtab.insert(shstrtab.end(), shstrName.begin(), shstrName.end());
    shstrtab.push_back(0);

    std::vector<uint8_t> elf(64, 0);
    std::vector<uint64_t> sectFileOffsets;
    sectFileOffsets.reserve(sections.size());
    for (const auto& s : sections) {
        while (elf.size() % 16 != 0) {
            elf.push_back(0);
        }
        sectFileOffsets.push_back(elf.size());
        elf.insert(elf.end(), s.data.begin(), s.data.end());
    }
    while (elf.size() % 16 != 0) {
        elf.push_back(0);
    }
    const uint64_t shstrFileOff = elf.size();
    elf.insert(elf.end(), shstrtab.begin(), shstrtab.end());

    while (elf.size() % 16 != 0) {
        elf.push_back(0);
    }
    const uint64_t shoff = elf.size();
    const uint16_t shnum = static_cast<uint16_t>(sections.size() + 2);
    const uint16_t shstrndx = static_cast<uint16_t>(sections.size() + 1);
    elf.resize(shoff + static_cast<std::size_t>(shnum) * 64U, 0);

    // ELF64 Header
    elf[0] = 0x7FU;
    elf[1] = 'E';
    elf[2] = 'L';
    elf[3] = 'F';
    elf[4] = 2;   // ELFCLASS64
    elf[5] = 1;   // ELFDATA2LSB
    elf[6] = 1;   // EV_CURRENT
    writeU16Le(elf, 16, 3);       // ET_DYN
    writeU16Le(elf, 18, 183);     // EM_AARCH64
    writeU32Le(elf, 20, 1);       // EV_CURRENT
    writeU64Le(elf, 40, shoff);   // e_shoff
    writeU16Le(elf, 52, 64);      // e_ehsize
    writeU16Le(elf, 58, 64);      // e_shentsize
    writeU16Le(elf, 60, shnum);   // e_shnum
    writeU16Le(elf, 62, shstrndx);

    auto writeShdr = [&](uint16_t idx, uint32_t nameOff, uint64_t addr, uint64_t offset,
                         uint64_t sz, uint64_t entsz) {
        const std::size_t base = static_cast<std::size_t>(shoff) + static_cast<std::size_t>(idx) * 64U;
        writeU32Le(elf, base + 0, nameOff);
        writeU64Le(elf, base + 16, addr);
        writeU64Le(elf, base + 24, offset);
        writeU64Le(elf, base + 32, sz);
        writeU64Le(elf, base + 56, entsz);
    };

    for (std::size_t i = 0; i < sections.size(); ++i) {
        writeShdr(static_cast<uint16_t>(i + 1), nameOffsets[i], sections[i].vaddr,
                  sectFileOffsets[i], sections[i].data.size(), sections[i].entsize);
    }
    writeShdr(shstrndx, shstrNameOff, 0, shstrFileOff, shstrtab.size(), 0);
    return elf;
}

void testSinglePassAdrpAddAdrClobbersAndPrologues() {
    // Layout:
    // .rodata at VA 0x10000 (so strings before .text give negative page delta!)
    // .text   at VA 0x20000 (and a second rodata page at 0x11000..0x12000 or positive page delta)
    // Wait: to test BOTH negative AND positive page deltas in the same ELF, place:
    //   .rodata at VA 0x20000 (spanning 0x20000..0x22000)
    //   .text   at VA 0x21000? No, non-overlapping sections:
    //   Let's put .text at 0x20000 and .rodata at 0x30000 (positive delta +0x10 pages),
    //   AND test a second ELF with .rodata at 0x10000 and .text at 0x30000 (negative delta -0x20 pages)!

    // --- ELF 1: .text @ 0x20000, .rodata @ 0x30000 (positive page deltas + sh=1 + ADR) ---
    std::vector<uint8_t> rodata(0x2200, 0);
    auto placeString = [&](std::size_t offset, const std::string& s) -> uint64_t {
        std::memcpy(rodata.data() + offset, s.data(), s.size());
        rodata[offset + s.size()] = 0;
        return 0x30000ULL + static_cast<uint64_t>(offset);
    };

    // Exact page-aligned string at 0x31000 to verify sh=1 (LSL #12)!
    const uint64_t vaPageAligned = placeString(0x1000, "setmaxplayers");
    const uint64_t vaLevelTick = placeString(0x0128, "Level::tick");
    const uint64_t vaAdrTarget = placeString(0x0240, "ClientInstance");
    const uint64_t vaRodataOnly = placeString(0x0380, "ServerNetworkHandler");
    const uint64_t vaClobbered = placeString(0x04A0, "ParticleEngine");
    // Extra strings for keyword discovery
    (void)placeString(0x0520, "ActorRenderDispatcher::render");
    (void)placeString(0x0580, "BlockActorRenderDispatcher::render");

    std::vector<uint8_t> text;
    constexpr uint64_t kTextBase = 0x20000ULL;
    auto curPc = [&]() -> uint64_t { return kTextBase + static_cast<uint64_t>(text.size()); };

    // Function 1 @ 0x20000: PACIASP + SUB SP, SP, #0x40 + STP X29, X30, [SP, #-0x10]!
    // Tests ADRP+ADD with intervening STR + MOV to unrelated reg (must match!).
    const uint64_t fn1Rva = curPc();
    appendInsn(text, kInsnPaciasp);
    appendInsn(text, encodeSubSpImm64(0x40));
    appendInsn(text, encodeStpFpLrPreIndex(-16));
    appendInsn(text, encodeAdrp(0, curPc(), vaLevelTick));
    appendInsn(text, encodeStrUnsigned64(2, 31, 1)); // STR X2, [SP, #8] (does NOT clobber X0)
    appendInsn(text, encodeMovReg64(1, 2));          // MOV X1, X2 (does NOT clobber X0)
    const uint64_t xref1Pc = curPc();
    appendInsn(text, encodeAddImm64(0, 0, static_cast<uint32_t>(vaLevelTick & 0xFFFU), false));
    appendInsn(text, kInsnRet);

    // Function 2: SUB SP, SP, #0x20 prologue + sh=1 (ADD X3, X3, #1, LSL #12) reaching 0x31000 from ADRP 0x30000!
    const uint64_t fn2Rva = curPc();
    appendInsn(text, encodeSubSpImm64(0x20));
    appendInsn(text, encodeAdrp(3, curPc(), vaPageAligned - 0x1000ULL));
    const uint64_t xref2Pc = curPc();
    appendInsn(text, encodeAddImm64(3, 3, 1U, true)); // sh=1 -> +0x1000
    appendInsn(text, kInsnRet);

    // Function 3: STP X29, X30, [SP, #-0x20]! prologue + ADR X4, vaAdrTarget
    const uint64_t fn3Rva = curPc();
    appendInsn(text, encodeStpFpLrPreIndex(-32));
    appendInsn(text, kInsnNop);
    const uint64_t xref3Pc = curPc();
    appendInsn(text, encodeAdr(4, curPc(), vaAdrTarget));
    appendInsn(text, kInsnRet);

    // Function 4: Clobber rejection tests targeting vaClobbered (MUST produce ZERO xrefs!)
    appendInsn(text, encodeSubSpImm64(0x30));
    // Case 4a: MOV X5, X6 clobbers X5 between ADRP and ADD
    appendInsn(text, encodeAdrp(5, curPc(), vaClobbered));
    appendInsn(text, encodeMovReg64(5, 6));
    appendInsn(text, encodeAddImm64(5, 5, static_cast<uint32_t>(vaClobbered & 0xFFFU), false));
    // Case 4b: LDR X6, [X7] clobbers X6 between ADRP and ADD
    appendInsn(text, encodeAdrp(6, curPc(), vaClobbered));
    appendInsn(text, encodeLdrUnsigned64(6, 7, 0));
    appendInsn(text, encodeAddImm64(6, 6, static_cast<uint32_t>(vaClobbered & 0xFFFU), false));
    // Case 4c: BL clobbers caller-saved X0 between ADRP and ADD
    appendInsn(text, encodeAdrp(0, curPc(), vaClobbered));
    appendInsn(text, encodeBl(4));
    appendInsn(text, encodeAddImm64(0, 0, static_cast<uint32_t>(vaClobbered & 0xFFFU), false));
    // Case 4d: Intervening ADRP to a different page overwrites X8
    appendInsn(text, encodeAdrp(8, curPc(), vaClobbered));
    appendInsn(text, encodeAdrp(8, curPc(), 0x99000ULL));
    appendInsn(text, encodeAddImm64(8, 8, static_cast<uint32_t>(vaClobbered & 0xFFFU), false));
    // Case 4e: Wrong sh=1 shift on non-page-aligned offset must NOT match
    appendInsn(text, encodeAdrp(9, curPc(), vaClobbered));
    appendInsn(text, encodeAddImm64(9, 9, static_cast<uint32_t>(vaClobbered & 0xFFFU), true));
    appendInsn(text, kInsnRet);

    const std::vector<SyntheticSection> sections1 = {
        {".text", kTextBase, 0, text},
        {".rodata", 0x30000ULL, 0, rodata},
        // Intentionally omit .eh_frame to verify missing .eh_frame handling!
    };
    const auto elf1 = buildSyntheticElf64AArch64(sections1);

    const std::vector<bo::AnchorSpec> specs = {
        {"level_tick", "Level::tick"},
        {"cmd_setmaxplayers", "setmaxplayers"},
        {"client_instance", "ClientInstance"},
        {"server_network_handler", "ServerNetworkHandler"},
        {"particle_engine", "ParticleEngine"},
        {"missing_anchor", "NonExistentSymbol"},
    };
    const auto report1 = bo::analyzeArm64ElfBuffer(
        elf1.data(), elf1.size(), "/data/app/test/libminecraftpe.so", specs,
        {"ActorRender", "BlockActorRender", "Level::tick"});

    BO_EXPECT(report1.ok);
    BO_EXPECT(report1.is_elf64_aarch64);
    BO_EXPECT(!report1.has_eh_frame);
    BO_EXPECT(report1.text_section.found && report1.text_section.vaddr == kTextBase);
    BO_EXPECT(report1.rodata_section.found && report1.rodata_section.vaddr == 0x30000ULL);
    BO_EXPECT(report1.anchors.size() == 6);

    // 0: Level::tick -> resolved via ADRP+ADD, PACIASP prologue
    BO_EXPECT(report1.anchors[0].status == "resolved");
    BO_EXPECT(report1.anchors[0].xrefs.size() == 1);
    if (report1.anchors[0].xrefs.size() == 1) {
        BO_EXPECT(report1.anchors[0].xrefs[0].xref_rva == xref1Pc);
        BO_EXPECT(report1.anchors[0].xrefs[0].target_va == vaLevelTick);
        BO_EXPECT(report1.anchors[0].xrefs[0].instruction_kind == "adrp+add");
        BO_EXPECT(report1.anchors[0].xrefs[0].function_rva == fn1Rva);
        BO_EXPECT(report1.anchors[0].xrefs[0].prologue_kind == "paciasp");
        BO_EXPECT(report1.anchors[0].xrefs[0].prologue_hex.size() == 64); // 32 bytes
    }

    // 1: setmaxplayers -> resolved via ADRP+ADD with sh=1, SUB SP prologue
    BO_EXPECT(report1.anchors[1].status == "resolved");
    BO_EXPECT(report1.anchors[1].xrefs.size() == 1);
    if (report1.anchors[1].xrefs.size() == 1) {
        BO_EXPECT(report1.anchors[1].xrefs[0].xref_rva == xref2Pc);
        BO_EXPECT(report1.anchors[1].xrefs[0].target_va == vaPageAligned);
        BO_EXPECT(report1.anchors[1].xrefs[0].function_rva == fn2Rva);
        BO_EXPECT(report1.anchors[1].xrefs[0].prologue_kind == "sub_sp");
    }

    // 2: ClientInstance -> resolved via ADR, STP X29, X30 prologue
    BO_EXPECT(report1.anchors[2].status == "resolved");
    BO_EXPECT(report1.anchors[2].xrefs.size() == 1);
    if (report1.anchors[2].xrefs.size() == 1) {
        BO_EXPECT(report1.anchors[2].xrefs[0].xref_rva == xref3Pc);
        BO_EXPECT(report1.anchors[2].xrefs[0].target_va == vaAdrTarget);
        BO_EXPECT(report1.anchors[2].xrefs[0].instruction_kind == "adr");
        BO_EXPECT(report1.anchors[2].xrefs[0].function_rva == fn3Rva);
        BO_EXPECT(report1.anchors[2].xrefs[0].prologue_kind == "stp_fp_lr");
    }

    // 3: ServerNetworkHandler -> in .rodata with 0 xrefs -> rodata_only_no_direct_text_xref
    BO_EXPECT(report1.anchors[3].status == "rodata_only_no_direct_text_xref");
    BO_EXPECT(report1.anchors[3].rodata_vas.size() == 1);
    BO_EXPECT(report1.anchors[3].rodata_vas[0] == vaRodataOnly);
    BO_EXPECT(report1.anchors[3].xrefs.empty());

    // 4: ParticleEngine -> all 5 clobbered/shifted patterns MUST be rejected!
    BO_EXPECT(report1.anchors[4].status == "rodata_only_no_direct_text_xref");
    BO_EXPECT(report1.anchors[4].xrefs.empty());

    // 5: NonExistentSymbol -> not_found_in_rodata
    BO_EXPECT(report1.anchors[5].status == "not_found_in_rodata");
    BO_EXPECT(report1.anchors[5].rodata_vas.empty());

    // Keyword discovery check ("ActorRender" matches both ActorRenderDispatcher and BlockActorRenderDispatcher)
    BO_EXPECT(report1.keyword_discovery.size() == 3);
    BO_EXPECT(report1.keyword_discovery[0].matches.size() == 2);
    BO_EXPECT(report1.keyword_discovery[0].matches[0].value == "ActorRenderDispatcher::render");
    BO_EXPECT(report1.keyword_discovery[0].matches[1].value == "BlockActorRenderDispatcher::render");
    BO_EXPECT(report1.keyword_discovery[1].matches.size() == 1);
    BO_EXPECT(report1.keyword_discovery[1].matches[0].value == "BlockActorRenderDispatcher::render");
    BO_EXPECT(report1.keyword_discovery[2].matches.size() == 1);

    // Atomic JSON write check
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto outPath = std::filesystem::temp_directory_path() /
                         ("bo_engine_probe_" + std::to_string(now) + ".json");
    BO_EXPECT(bo::writeEngineProbeAtomically(outPath, report1, bo::kModVersion));
    std::ifstream in(outPath);
    const auto parsed = nlohmann::json::parse(in);
    BO_EXPECT(parsed.at("ok") == true);
    BO_EXPECT(parsed.at("read_only_probe") == true);
    BO_EXPECT(parsed.at("elf").at("has_eh_frame") == false);
    BO_EXPECT(parsed.at("summary").at("resolved_anchors") == 3);
    BO_EXPECT(parsed.at("summary").at("rodata_only_anchors") == 2);
    BO_EXPECT(parsed.at("summary").at("total_xrefs") == 3);
    std::error_code ec;
    std::filesystem::remove(outPath, ec);
}

void testNegativePageDeltaAndEhFramePresent() {
    // .rodata @ 0x10000, .text @ 0x50000 -> negative ADRP page delta (-0x40 pages)
    std::vector<uint8_t> rodata(0x400, 0);
    const std::string s = "Level::tick";
    std::memcpy(rodata.data() + 0x1BC, s.data(), s.size());
    const uint64_t targetVa = 0x101BCULL;

    std::vector<uint8_t> text;
    constexpr uint64_t kTextBase = 0x50000ULL;
    auto curPc = [&]() -> uint64_t { return kTextBase + static_cast<uint64_t>(text.size()); };

    const uint64_t fnRva = curPc();
    appendInsn(text, encodeSubSpImm64(0x10));
    appendInsn(text, encodeAdrp(12, curPc(), targetVa));
    const uint64_t xrefPc = curPc();
    appendInsn(text, encodeAddImm64(12, 12, static_cast<uint32_t>(targetVa & 0xFFFU), false));
    appendInsn(text, kInsnRet);

    const std::vector<uint8_t> ehFrame(64, 0x01);
    const std::vector<uint8_t> dynsym(72, 0x00); // 3 * 24-byte Elf64_Sym entries
    const std::vector<SyntheticSection> sections = {
        {".rodata", 0x10000ULL, 0, rodata},
        {".text", kTextBase, 0, text},
        {".eh_frame", 0x60000ULL, 0, ehFrame},
        {".dynsym", 0x70000ULL, 24, dynsym},
    };
    const auto elf = buildSyntheticElf64AArch64(sections);

    const auto report = bo::analyzeArm64ElfBuffer(
        elf.data(), elf.size(), "/test/neg.so", {{"level_tick", "Level::tick"}}, {});
    BO_EXPECT(report.ok);
    BO_EXPECT(report.has_eh_frame);
    BO_EXPECT(report.has_dynsym);
    BO_EXPECT(report.dynsym_count == 3);
    BO_EXPECT(report.anchors.size() == 1);
    BO_EXPECT(report.anchors[0].status == "resolved");
    BO_EXPECT(report.anchors[0].xrefs.size() == 1);
    if (report.anchors[0].xrefs.size() == 1) {
        BO_EXPECT(report.anchors[0].xrefs[0].xref_rva == xrefPc);
        BO_EXPECT(report.anchors[0].xrefs[0].target_va == targetVa);
        BO_EXPECT(report.anchors[0].xrefs[0].function_rva == fnRva);
    }
}

void testTruncatedAndCorruptBuffersRejectedSafely() {
    const auto nullRep = bo::analyzeArm64ElfBuffer(nullptr, 0);
    BO_EXPECT(!nullRep.ok);
    BO_EXPECT(!nullRep.error.empty());

    const std::vector<uint8_t> tiny = {0x7F, 'E', 'L', 'F'};
    const auto tinyRep = bo::analyzeArm64ElfBuffer(tiny.data(), tiny.size());
    BO_EXPECT(!tinyRep.ok);

    // Valid ELF64 header but wrong machine (x86_64 = 62)
    std::vector<uint8_t> wrongMachine(128, 0);
    wrongMachine[0] = 0x7F;
    wrongMachine[1] = 'E';
    wrongMachine[2] = 'L';
    wrongMachine[3] = 'F';
    wrongMachine[4] = 2;
    wrongMachine[5] = 1;
    writeU16Le(wrongMachine, 18, 62);
    const auto wrongRep = bo::analyzeArm64ElfBuffer(wrongMachine.data(), wrongMachine.size());
    BO_EXPECT(!wrongRep.ok);
    BO_EXPECT(!wrongRep.is_elf64_aarch64);

    // Valid AArch64 header with out-of-bounds shoff
    std::vector<uint8_t> badShoff(128, 0);
    badShoff[0] = 0x7F;
    badShoff[1] = 'E';
    badShoff[2] = 'L';
    badShoff[3] = 'F';
    badShoff[4] = 2;
    badShoff[5] = 1;
    writeU16Le(badShoff, 18, 183);
    writeU64Le(badShoff, 40, 0xFFFF0000ULL);
    writeU16Le(badShoff, 58, 64);
    writeU16Le(badShoff, 60, 4);
    writeU16Le(badShoff, 62, 1);
    const auto badShoffRep = bo::analyzeArm64ElfBuffer(badShoff.data(), badShoff.size());
    BO_EXPECT(!badShoffRep.ok);
    BO_EXPECT(badShoffRep.is_elf64_aarch64);
}

} // namespace

int main() {
    testSinglePassAdrpAddAdrClobbersAndPrologues();
    testNegativePageDeltaAndEhFramePresent();
    testTruncatedAndCorruptBuffersRejectedSafely();

    if (gFailures > 0) {
        std::cerr << "test_arm64_xref_resolver failed with " << gFailures << " error(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "test_arm64_xref_resolver passed\n";
    return EXIT_SUCCESS;
}
