#pragma once

#include <filesystem>

#include "bo/MapsProbe.hpp"

#include <pl/Logger.hpp>

namespace bo {

// Zero-root, strictly read-only in-process ARM64 ADRP+ADD xref scanner runner.
// Maps libminecraftpe.so via PROT_READ MAP_PRIVATE mmap + RAII munmap (near-zero RSS),
// runs single-pass Arm64XrefResolver, and atomically writes data/engine_probe.json.
// Installs ZERO libminecraftpe.so hooks or patches.
bool runEngineProbeOnce(const MapsProbeResult& probe,
                        const std::filesystem::path& outputPath,
                        pl::log::Logger& logger) noexcept;

} // namespace bo
