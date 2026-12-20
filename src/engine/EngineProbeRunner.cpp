#include "engine/EngineProbeRunner.hpp"

#include "bo/Arm64XrefResolver.hpp"
#include "bo/Version.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <link.h>
#include <string>
#include <string_view>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace bo {

namespace {

[[nodiscard]] std::string toLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char ch : sv) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

[[nodiscard]] bool isMinecraftPeLibraryPath(std::string_view path) {
    if (path.empty() || path.front() != '/') {
        return false;
    }
    const auto slash = path.rfind('/');
    const std::string_view base = (slash == std::string_view::npos) ? path : path.substr(slash + 1);
    const std::string lowerBase = toLowerAscii(base);
    return lowerBase == "libminecraftpe.so";
}

struct PhdrSearchState {
    std::string foundPath{};
};

int phdrCallback(struct dl_phdr_info* info, std::size_t /*size*/, void* data) {
    if (info == nullptr || info->dlpi_name == nullptr || data == nullptr) {
        return 0;
    }
    const std::string_view name(info->dlpi_name);
    if (isMinecraftPeLibraryPath(name)) {
        auto* state = static_cast<PhdrSearchState*>(data);
        state->foundPath = std::string(name);
        return 1; // stop iteration
    }
    return 0;
}

[[nodiscard]] std::string resolveMinecraftPePath(const MapsProbeResult& probe) {
    for (const auto& libPath : probe.mapped_libraries) {
        if (isMinecraftPeLibraryPath(libPath)) {
            return libPath;
        }
    }
    PhdrSearchState state{};
    (void)dl_iterate_phdr(&phdrCallback, &state);
    return state.foundPath;
}

class ScopedFd {
  public:
    explicit ScopedFd(int fd) noexcept : mFd(fd) {}
    ~ScopedFd() {
        if (mFd >= 0) {
            ::close(mFd);
        }
    }
    ScopedFd(const ScopedFd&) = delete;
    ScopedFd& operator=(const ScopedFd&) = delete;

    [[nodiscard]] int get() const noexcept { return mFd; }
    [[nodiscard]] bool valid() const noexcept { return mFd >= 0; }

  private:
    int mFd = -1;
};

class ScopedReadOnlyMmap {
  public:
    ScopedReadOnlyMmap(int fd, std::size_t length) noexcept : mLength(length) {
        if (fd >= 0 && length > 0) {
            void* ptr = ::mmap(nullptr, length, PROT_READ, MAP_PRIVATE, fd, 0);
            if (ptr != MAP_FAILED) {
                mPtr = ptr;
            }
        }
    }
    ~ScopedReadOnlyMmap() {
        if (mPtr != nullptr && mLength > 0) {
            ::munmap(mPtr, mLength);
        }
    }
    ScopedReadOnlyMmap(const ScopedReadOnlyMmap&) = delete;
    ScopedReadOnlyMmap& operator=(const ScopedReadOnlyMmap&) = delete;

    [[nodiscard]] const uint8_t* data() const noexcept {
        return static_cast<const uint8_t*>(mPtr);
    }
    [[nodiscard]] std::size_t size() const noexcept { return mLength; }
    [[nodiscard]] bool valid() const noexcept { return mPtr != nullptr; }

  private:
    void* mPtr = nullptr;
    std::size_t mLength = 0;
};

} // namespace

bool runEngineProbeOnce(const MapsProbeResult& probe,
                        const std::filesystem::path& outputPath,
                        pl::log::Logger& logger) noexcept {
    try {
        const std::string libPath = resolveMinecraftPePath(probe);
        if (libPath.empty()) {
            EngineProbeReport report{};
            report.ok = false;
            report.error = "libminecraftpe.so path not found in /proc/self/maps or dl_iterate_phdr";
            (void)writeEngineProbeAtomically(outputPath, report, kModVersion);
            logger.warn("EngineProbe: {}", report.error);
            return false;
        }

        const ScopedFd fd(::open(libPath.c_str(), O_RDONLY | O_CLOEXEC));
        if (!fd.valid()) {
            EngineProbeReport report{};
            report.ok = false;
            report.library_path = libPath;
            report.error = std::string("Failed to open libminecraftpe.so O_RDONLY: ") +
                           std::strerror(errno);
            (void)writeEngineProbeAtomically(outputPath, report, kModVersion);
            logger.warn("EngineProbe: {}", report.error);
            return false;
        }

        struct stat st{};
        if (::fstat(fd.get(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
            EngineProbeReport report{};
            report.ok = false;
            report.library_path = libPath;
            report.error = "fstat failed or libminecraftpe.so is not a non-empty regular file";
            (void)writeEngineProbeAtomically(outputPath, report, kModVersion);
            logger.warn("EngineProbe: {}", report.error);
            return false;
        }

        const auto fileSize = static_cast<std::size_t>(st.st_size);
        const ScopedReadOnlyMmap mapped(fd.get(), fileSize);
        if (!mapped.valid()) {
            EngineProbeReport report{};
            report.ok = false;
            report.library_path = libPath;
            report.file_size = static_cast<uint64_t>(fileSize);
            report.error =
                std::string("mmap(PROT_READ, MAP_PRIVATE) failed: ") + std::strerror(errno);
            (void)writeEngineProbeAtomically(outputPath, report, kModVersion);
            logger.warn("EngineProbe: {}", report.error);
            return false;
        }

        const EngineProbeReport report =
            analyzeArm64ElfBuffer(mapped.data(), mapped.size(), libPath);

        if (!writeEngineProbeAtomically(outputPath, report, kModVersion)) {
            logger.warn("EngineProbe: failed to write {}", outputPath.string());
            return false;
        }

        std::size_t resolvedCount = 0;
        std::size_t rodataOnlyCount = 0;
        std::size_t totalXrefs = 0;
        for (const auto& anchor : report.anchors) {
            if (anchor.status == "resolved") {
                ++resolvedCount;
            } else if (anchor.status == "rodata_only_no_direct_text_xref") {
                ++rodataOnlyCount;
            }
            totalXrefs += anchor.xrefs.size();
        }

        if (report.ok) {
            logger.info("EngineProbe: wrote {} in {} ms (eh_frame={}, resolved={}/{}, "
                        "rodata_only={}, total_xrefs={}, file_bytes={})",
                        outputPath.string(), report.elapsed_ms,
                        report.has_eh_frame ? "true" : "false", resolvedCount,
                        report.anchors.size(), rodataOnlyCount, totalXrefs, report.file_size);
        } else {
            logger.warn("EngineProbe: analysis failed for {} ({}) in {} ms", libPath, report.error,
                        report.elapsed_ms);
        }
        return report.ok;
    } catch (const std::exception& ex) {
        logger.error("EngineProbe: exception: {}", ex.what());
        return false;
    } catch (...) {
        logger.error("EngineProbe: unknown exception");
        return false;
    }
}

} // namespace bo
