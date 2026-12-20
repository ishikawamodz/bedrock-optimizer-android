#include "bo/SafeMode.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

int gFailures = 0;

void expect(bool condition, const char* expr, int line) {
    if (!condition) {
        std::cerr << "FAIL [test_safe_mode.cpp:" << line << "]: " << expr << '\n';
        ++gFailures;
    }
}

#define BO_EXPECT(expr) expect((expr), #expr, __LINE__)

class ScopedTempDir {
  public:
    explicit ScopedTempDir(const std::string& tag) {
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        mPath = std::filesystem::temp_directory_path() /
                ("bo_test_safemode_" + tag + "_" + std::to_string(now));
        std::filesystem::create_directories(mPath);
    }

    ~ScopedTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(mPath, ec);
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return mPath; }

  private:
    std::filesystem::path mPath;
};

void testTwoStrikeProgression() {
    ScopedTempDir dir("two_strike");
    const auto stateFile = dir.path() / "safe_mode_state.json";

    // Boot 1: 0 -> 1 (normal)
    {
        bo::SafeModeController ctrl(stateFile);
        const auto d1 = ctrl.onLoadBegin("0.1.0", 2, false);
        BO_EXPECT(!d1.active);
        BO_EXPECT(d1.strikes == 1);
        BO_EXPECT(d1.reason == bo::SafeModeReason::NormalBoot);
        BO_EXPECT(std::filesystem::exists(stateFile));
    }

    // Simulated early crash before boot grace elapsed -> Boot 2: 1 -> 2 (normal)
    {
        bo::SafeModeController ctrl(stateFile);
        const auto d2 = ctrl.onLoadBegin("0.1.0", 2, false);
        BO_EXPECT(!d2.active);
        BO_EXPECT(d2.strikes == 2);
        BO_EXPECT(d2.reason == bo::SafeModeReason::NormalBoot);
    }

    // Simulated second early crash -> Boot 3: strikes == 2 >= max(2) -> Safe Mode!
    {
        bo::SafeModeController ctrl(stateFile);
        const auto d3 = ctrl.onLoadBegin("0.1.0", 2, false);
        BO_EXPECT(d3.active);
        BO_EXPECT(d3.strikes == 2);
        BO_EXPECT(d3.reason == bo::SafeModeReason::BootStrikeLimitReached);
        BO_EXPECT(ctrl.currentState().safe_mode_triggered);

        // Clean shutdown while in Safe Mode must NOT clear strikes.
        BO_EXPECT(ctrl.onCleanShutdown(true));
        BO_EXPECT(ctrl.currentState().boot_strikes == 2);
        BO_EXPECT(ctrl.currentState().safe_mode_triggered);
    }
}

void testBootGraceResetPreventsRecentsSigkillFalseTrip() {
    ScopedTempDir dir("boot_grace");
    const auto stateFile = dir.path() / "safe_mode_state.json";

    for (int i = 0; i < 5; ++i) {
        bo::SafeModeController ctrl(stateFile);
        const auto decision = ctrl.onLoadBegin("0.1.0", 2, false);
        BO_EXPECT(!decision.active);
        BO_EXPECT(decision.strikes == 1);
        BO_EXPECT(ctrl.onBootGraceElapsed());
        BO_EXPECT(ctrl.currentState().boot_strikes == 0);
        BO_EXPECT(ctrl.currentState().last_clean_boot);
        BO_EXPECT(!ctrl.currentState().safe_mode_triggered);
        // Simulate SIGKILL from Android Recents (no onCleanShutdown called).
    }
}

void testCleanShutdownBeforeGraceResetsStrikes() {
    ScopedTempDir dir("clean_shutdown");
    const auto stateFile = dir.path() / "safe_mode_state.json";

    {
        bo::SafeModeController ctrl(stateFile);
        const auto d1 = ctrl.onLoadBegin("0.1.0", 2, false);
        BO_EXPECT(!d1.active);
        BO_EXPECT(d1.strikes == 1);
        BO_EXPECT(ctrl.onCleanShutdown(false));
        BO_EXPECT(ctrl.currentState().boot_strikes == 0);
        BO_EXPECT(ctrl.currentState().last_clean_boot);
    }

    // Next boot starts fresh at strike 1.
    {
        bo::SafeModeController ctrl(stateFile);
        const auto d2 = ctrl.onLoadBegin("0.1.0", 2, false);
        BO_EXPECT(!d2.active);
        BO_EXPECT(d2.strikes == 1);
    }
}

void testModVersionBumpAutoResetsStrikes() {
    ScopedTempDir dir("version_bump");
    const auto stateFile = dir.path() / "safe_mode_state.json";

    // Trip Safe Mode on v0.1.0
    {
        bo::SafeModeController ctrl(stateFile);
        (void)ctrl.onLoadBegin("0.1.0", 2, false);
        (void)ctrl.onLoadBegin("0.1.0", 2, false);
        const auto tripped = ctrl.onLoadBegin("0.1.0", 2, false);
        BO_EXPECT(tripped.active);
        BO_EXPECT(tripped.reason == bo::SafeModeReason::BootStrikeLimitReached);
    }

    // Upgrade to v0.2.0 -> auto-resets strikes to 0, then increments to 1 for this boot
    {
        bo::SafeModeController ctrl(stateFile);
        const auto upgraded = ctrl.onLoadBegin("0.2.0", 2, false);
        BO_EXPECT(!upgraded.active);
        BO_EXPECT(upgraded.strikes == 1);
        BO_EXPECT(upgraded.reason == bo::SafeModeReason::NormalBoot);
        BO_EXPECT(!upgraded.diagnostic_note.empty());
        BO_EXPECT(ctrl.currentState().mod_version == "0.2.0");
    }
}

void testForceSafeMode() {
    ScopedTempDir dir("force_safe");
    const auto stateFile = dir.path() / "safe_mode_state.json";

    bo::SafeModeController ctrl(stateFile);
    const auto forced = ctrl.onLoadBegin("0.1.0", 2, true);
    BO_EXPECT(forced.active);
    BO_EXPECT(forced.strikes == 0);
    BO_EXPECT(forced.reason == bo::SafeModeReason::ForcedByConfig);

    // Turning force_safe_mode back off boots normally without spurious strikes.
    const auto normal = ctrl.onLoadBegin("0.1.0", 2, false);
    BO_EXPECT(!normal.active);
    BO_EXPECT(normal.strikes == 1);
    BO_EXPECT(normal.reason == bo::SafeModeReason::NormalBoot);
}

void testCorruptAndTruncatedStateRecovery() {
    ScopedTempDir dir("corrupt");
    const auto stateFile = dir.path() / "safe_mode_state.json";

    // Case 1: Truncated garbage JSON
    {
        std::ofstream out(stateFile, std::ios::binary | std::ios::trunc);
        out << "{\"mod_version\": \"0.1.0\", \"boot_strikes\": ";
    }
    {
        bo::SafeModeController ctrl(stateFile);
        const auto recovered = ctrl.onLoadBegin("0.1.0", 2, false);
        BO_EXPECT(!recovered.active);
        BO_EXPECT(recovered.strikes == 1);
        BO_EXPECT(!recovered.diagnostic_note.empty());
    }

    // Case 2: Negative boot strikes
    {
        std::ofstream out(stateFile, std::ios::binary | std::ios::trunc);
        out << R"({"mod_version":"0.1.0","boot_strikes":-3,"last_clean_boot":false,"safe_mode_triggered":false})";
    }
    {
        bo::SafeModeController ctrl(stateFile);
        const auto recovered = ctrl.onLoadBegin("0.1.0", 2, false);
        BO_EXPECT(!recovered.active);
        BO_EXPECT(recovered.strikes == 1);
        BO_EXPECT(!recovered.diagnostic_note.empty());
    }
}

void testAtomicRenameLeavesNoTempFiles() {
    ScopedTempDir dir("atomic");
    const auto target = dir.path() / "nested" / "safe_mode_state.json";

    BO_EXPECT(bo::writeFileAtomically(target, "{\"ok\":true}\n"));
    BO_EXPECT(std::filesystem::exists(target));

    int fileCount = 0;
    for (const auto& entry : std::filesystem::directory_iterator(target.parent_path())) {
        ++fileCount;
        BO_EXPECT(entry.path().filename() == "safe_mode_state.json");
    }
    BO_EXPECT(fileCount == 1);
}

void testConcurrentAndIdempotentShutdown() {
    ScopedTempDir dir("concurrent");
    const auto stateFile = dir.path() / "safe_mode_state.json";

    bo::SafeModeController ctrl(stateFile);
    const auto d = ctrl.onLoadBegin("0.1.0", 2, false);
    BO_EXPECT(!d.active);

    std::atomic<int> successCount{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&]() {
            if (ctrl.onBootGraceElapsed()) {
                ++successCount;
            }
            if (ctrl.onCleanShutdown(false)) {
                ++successCount;
            }
        });
    }
    for (auto& t : threads) {
        t.join();
    }

    BO_EXPECT(successCount.load() == 8);
    BO_EXPECT(ctrl.currentState().boot_strikes == 0);
    BO_EXPECT(ctrl.currentState().last_clean_boot);
}

void testManualStrikeResetClearsTrippedSafeMode() {
    ScopedTempDir dir("manual_reset");
    const auto stateFile = dir.path() / "safe_mode_state.json";

    // Trip Safe Mode on v0.2.0
    {
        bo::SafeModeController ctrl(stateFile);
        (void)ctrl.onLoadBegin("0.2.0", 2, false);
        (void)ctrl.onLoadBegin("0.2.0", 2, false);
        const auto tripped = ctrl.onLoadBegin("0.2.0", 2, false);
        BO_EXPECT(tripped.active);
        BO_EXPECT(tripped.strikes == 2);
        BO_EXPECT(tripped.reason == bo::SafeModeReason::BootStrikeLimitReached);
        BO_EXPECT(ctrl.currentState().safe_mode_triggered);
    }

    // Trigger non-root manual reset BEFORE onLoadBegin(), then boot normally.
    {
        bo::SafeModeController ctrl(stateFile);
        BO_EXPECT(ctrl.resetStrikesManually("0.2.0"));
        BO_EXPECT(ctrl.currentState().mod_version == "0.2.0");
        BO_EXPECT(ctrl.currentState().boot_strikes == 0);
        BO_EXPECT(ctrl.currentState().last_clean_boot);
        BO_EXPECT(!ctrl.currentState().safe_mode_triggered);

        const auto recovered = ctrl.onLoadBegin("0.2.0", 2, false);
        BO_EXPECT(!recovered.active);
        BO_EXPECT(recovered.strikes == 1);
        BO_EXPECT(recovered.reason == bo::SafeModeReason::NormalBoot);
    }
}

} // namespace

int main() {
    testTwoStrikeProgression();
    testBootGraceResetPreventsRecentsSigkillFalseTrip();
    testCleanShutdownBeforeGraceResetsStrikes();
    testModVersionBumpAutoResetsStrikes();
    testForceSafeMode();
    testCorruptAndTruncatedStateRecovery();
    testAtomicRenameLeavesNoTempFiles();
    testConcurrentAndIdempotentShutdown();
    testManualStrikeResetClearsTrippedSafeMode();

    if (gFailures > 0) {
        std::cerr << "test_safe_mode failed with " << gFailures << " error(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "test_safe_mode passed\n";
    return EXIT_SUCCESS;
}
