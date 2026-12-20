#pragma once

#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>

namespace bo {

enum class SafeModeReason {
    NormalBoot,
    ForcedByConfig,
    BootStrikeLimitReached,
};

[[nodiscard]] std::string_view toString(SafeModeReason reason) noexcept;

struct SafeModeState {
    std::string mod_version;
    int boot_strikes = 0;
    bool last_clean_boot = false;
    bool safe_mode_triggered = false;

    bool operator==(const SafeModeState&) const = default;
};

struct SafeModeDecision {
    bool active = false;
    int strikes = 0;
    SafeModeReason reason = SafeModeReason::NormalBoot;
    std::string diagnostic_note;
};

[[nodiscard]] bool writeFileAtomically(const std::filesystem::path& targetPath,
                                       std::string_view content);

class SafeModeController {
  public:
    explicit SafeModeController(std::filesystem::path stateFilePath);

    [[nodiscard]] SafeModeDecision onLoadBegin(std::string_view currentModVersion,
                                               int maxBootStrikes,
                                               bool forceSafeMode);

    bool onBootGraceElapsed();

    bool onCleanShutdown(bool wasInSafeMode);

    bool resetStrikesManually(std::string_view currentModVersion);

    [[nodiscard]] SafeModeState currentState() const;

    [[nodiscard]] const std::filesystem::path& stateFilePath() const noexcept {
        return mStateFilePath;
    }

  private:
    bool persistLocked() const;

    std::filesystem::path mStateFilePath;
    mutable std::mutex mMutex;
    SafeModeState mState{};
};

} // namespace bo
