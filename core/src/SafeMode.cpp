#include "bo/SafeMode.hpp"

#include "bo/Config.hpp"

#include <algorithm>
#include <atomic>
#include <exception>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

namespace bo {

namespace {

using OrderedJson = nlohmann::ordered_json;

std::atomic<unsigned long long> gTempFileCounter{0};

std::string serializeState(const SafeModeState& state) {
    const OrderedJson json{
        {"mod_version", state.mod_version},
        {"boot_strikes", state.boot_strikes},
        {"last_clean_boot", state.last_clean_boot},
        {"safe_mode_triggered", state.safe_mode_triggered},
    };
    return json.dump(2) + "\n";
}

bool tryLoadState(const std::filesystem::path& path, SafeModeState& outState,
                  std::string& outNote) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || ec) {
        outNote = "No prior safe_mode_state.json found; initialized fresh state";
        return false;
    }

    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        outNote = "Unable to open safe_mode_state.json; recovered with fresh state";
        return false;
    }

    try {
        std::ostringstream buffer;
        buffer << stream.rdbuf();
        const auto parsed = nlohmann::json::parse(buffer.str());
        if (!parsed.is_object()) {
            outNote = "Corrupt safe_mode_state.json (root is not an object); recovered with fresh state";
            return false;
        }
        if (!parsed.contains("mod_version") || !parsed.at("mod_version").is_string() ||
            !parsed.contains("boot_strikes") || !parsed.at("boot_strikes").is_number_integer() ||
            !parsed.contains("last_clean_boot") || !parsed.at("last_clean_boot").is_boolean() ||
            !parsed.contains("safe_mode_triggered") ||
            !parsed.at("safe_mode_triggered").is_boolean()) {
            outNote = "Incomplete or malformed safe_mode_state.json; recovered with fresh state";
            return false;
        }

        const int strikes = parsed.at("boot_strikes").get<int>();
        if (strikes < 0) {
            outNote = "Negative boot_strikes in safe_mode_state.json; recovered with fresh state";
            return false;
        }

        outState.mod_version = parsed.at("mod_version").get<std::string>();
        outState.boot_strikes = strikes;
        outState.last_clean_boot = parsed.at("last_clean_boot").get<bool>();
        outState.safe_mode_triggered = parsed.at("safe_mode_triggered").get<bool>();
        return true;
    } catch (const std::exception& ex) {
        outNote = std::string("Unparseable safe_mode_state.json (") + ex.what() +
                  "); recovered with fresh state";
        return false;
    }
}

} // namespace

std::string_view toString(SafeModeReason reason) noexcept {
    switch (reason) {
    case SafeModeReason::NormalBoot:
        return "NormalBoot";
    case SafeModeReason::ForcedByConfig:
        return "ForcedByConfig";
    case SafeModeReason::BootStrikeLimitReached:
        return "BootStrikeLimitReached";
    }
    return "NormalBoot";
}

bool writeFileAtomically(const std::filesystem::path& targetPath, std::string_view content) {
    if (targetPath.empty()) {
        return false;
    }

    std::error_code ec;
    const auto parent = targetPath.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return false;
        }
    }

    const auto counter = gTempFileCounter.fetch_add(1, std::memory_order_relaxed);
    const std::filesystem::path tempPath =
        parent / (targetPath.filename().string() + ".tmp." + std::to_string(counter));

    {
        std::ofstream stream(tempPath, std::ios::binary | std::ios::trunc);
        if (!stream) {
            return false;
        }
        stream.write(content.data(), static_cast<std::streamsize>(content.size()));
        stream.flush();
        if (!stream.good()) {
            stream.close();
            std::filesystem::remove(tempPath, ec);
            return false;
        }
    }

    std::filesystem::rename(tempPath, targetPath, ec);
    if (ec) {
        std::error_code cleanupEc;
        std::filesystem::remove(tempPath, cleanupEc);
        return false;
    }

    return true;
}

SafeModeController::SafeModeController(std::filesystem::path stateFilePath)
    : mStateFilePath(std::move(stateFilePath)) {}

SafeModeDecision SafeModeController::onLoadBegin(std::string_view currentModVersion,
                                                 int maxBootStrikes,
                                                 bool forceSafeMode) {
    std::lock_guard<std::mutex> lock(mMutex);

    const int clampedMaxStrikes = std::clamp(maxBootStrikes, kMinBootStrikes, kMaxBootStrikes);

    SafeModeState loaded{};
    std::string note;
    const bool loadedOk = tryLoadState(mStateFilePath, loaded, note);
    bool needsPersist = false;

    if (!loadedOk) {
        mState = SafeModeState{
            .mod_version = std::string(currentModVersion),
            .boot_strikes = 0,
            .last_clean_boot = false,
            .safe_mode_triggered = false,
        };
        needsPersist = true;
    } else {
        mState = std::move(loaded);
        if (mState.mod_version != currentModVersion) {
            note = "Mod version changed from '" + mState.mod_version + "' to '" +
                   std::string(currentModVersion) + "'; reset boot strikes to 0";
            mState.mod_version = std::string(currentModVersion);
            mState.boot_strikes = 0;
            mState.safe_mode_triggered = false;
            needsPersist = true;
        }
    }

    if (forceSafeMode) {
        if (needsPersist) {
            (void)persistLocked();
        }
        return SafeModeDecision{
            .active = true,
            .strikes = mState.boot_strikes,
            .reason = SafeModeReason::ForcedByConfig,
            .diagnostic_note = std::move(note),
        };
    }

    if (mState.boot_strikes >= clampedMaxStrikes) {
        mState.safe_mode_triggered = true;
        (void)persistLocked();
        return SafeModeDecision{
            .active = true,
            .strikes = mState.boot_strikes,
            .reason = SafeModeReason::BootStrikeLimitReached,
            .diagnostic_note = std::move(note),
        };
    }

    mState.boot_strikes += 1;
    mState.safe_mode_triggered = false;
    mState.last_clean_boot = false;
    (void)persistLocked();

    return SafeModeDecision{
        .active = false,
        .strikes = mState.boot_strikes,
        .reason = SafeModeReason::NormalBoot,
        .diagnostic_note = std::move(note),
    };
}

bool SafeModeController::onBootGraceElapsed() {
    std::lock_guard<std::mutex> lock(mMutex);
    mState.boot_strikes = 0;
    mState.last_clean_boot = true;
    mState.safe_mode_triggered = false;
    return persistLocked();
}

bool SafeModeController::onCleanShutdown(bool wasInSafeMode) {
    std::lock_guard<std::mutex> lock(mMutex);
    if (wasInSafeMode) {
        return true;
    }
    mState.boot_strikes = 0;
    mState.last_clean_boot = true;
    mState.safe_mode_triggered = false;
    return persistLocked();
}

bool SafeModeController::resetStrikesManually(std::string_view currentModVersion) {
    std::lock_guard<std::mutex> lock(mMutex);
    mState.mod_version = std::string(currentModVersion);
    mState.boot_strikes = 0;
    mState.last_clean_boot = true;
    mState.safe_mode_triggered = false;
    return persistLocked();
}

SafeModeState SafeModeController::currentState() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mState;
}

bool SafeModeController::persistLocked() const {
    return writeFileAtomically(mStateFilePath, serializeState(mState));
}

} // namespace bo
