# PROGRESS.md — Bedrock Optimizer Android

## Current Status: Milestone L3A.1 (`v0.4.1` — Launch Blocker Fix, `.mcworld` World Import Reliability, Updater/Rebrand, Package ID Rename & Unclipped Landscape Navbar) — Complete

### Verified Upstream Pins & Submodules
- **`LiteLDev/LeviLauncher-Android` `v1.7.8`** (`50d3eb447d63e9665eb04de89e894fd39049664f`):
  - Forked cleanly under `launcher/` with Firebase Analytics, Firebase Crashlytics, `google-services`, `LauncherNewsMessagingService`, private `discord_partner_sdk.aar`, and unused `com.discord` queries stripped.
  - Preserves `namespace 'org.levimc.launcher'` so all 37 `libpreloader.so` and 9 `libleviworld.so` `Java_org_levimc_launcher_*` JNI symbols resolve cleanly.
  - Ships a 100% clean-room Apache-2.0 `libdiscord_partner_sdk.so` ABI shim (`launcher/app/src/main/cpp/discord_stub/`) providing POSIX `pthread_key_t` `__emutls_get_address` + 536 no-op `Discord_*` entry points so prebuilt `libgxcore.so` (`BIND_NOW`) loads cleanly for `NativeImageGuard`.
- **Pinned Git Submodules (`.gitmodules`)**:
  - `launcher/app/src/main/cpp/preloader` -> `LiteLDev/preloader-android` @ `cc08b40a31471d3e2dedb267f5f17b28da2b0604`
  - `launcher/app/src/main/cpp/libHttpClient` -> `microsoft/libHttpClient` @ `f8ae1d9cf931d9d55542865eee395adca5bdbe41`
- **Toolchain**: JDK `21`, Android NDK `28.2.13676358`, CMake `3.22.1`, Ninja, `arm64-v8a` only, API `28` min / `35` target / `36` compile, `c++_shared`, 16 KB `PT_LOAD` alignment (`0x4000`).

### Milestone L3A.1 (`v0.4.1`) Deliverables
- [x] **Bug 1 — `NativeImageGuard` Launch Blocker (`libgxcore.so` `DT_NEEDED` Closure)**:
  - Root cause verified via `llvm-readelf`: `libgxcore.so` (`BIND_NOW`) required `DT_NEEDED: libdiscord_partner_sdk.so`, 536 `Discord_*` symbols, and `__emutls_get_address`.
  - Built clean-room Apache-2.0 `libdiscord_partner_sdk.so` (`launcher/app/src/main/cpp/discord_stub/`, 16 KB aligned, zero networking/telemetry), propagated exact `Throwable` causes through `NativeBridgeHelper` / `NativeImageGuard`, and added an automated 13-library `lib/arm64-v8a/` `DT_NEEDED` + 537/537 symbol closure gate in `.github/workflows/ci.yml`.
- [x] **Bug 2 — `.mcworld` World Import Reliability (Launcher + `IntentHandler` + In-Game SAF Picker)**:
  - Aligned `WorldManager` and `ContentManager` with the active instance's isolated or shared `minecraftWorlds/` storage via `LauncherStorage.getActiveWorldsDir()`.
  - Hardened `ContentArchive.importWorldArchive()` and `MinecraftImportArchive` to unwrap wrapper-folder `.mcworld` archives, skip `__MACOSX/`, reject zip-slip and missing-`level.dat` archives atomically without leaving partial dirs, and generate collision-safe target directories.
  - Routed `.mcworld` / `.mctemplate` file-manager intents through direct `ContentArchive` extraction when Minecraft is not running (`IntentHandler` + `ResourcepackHandler`), and fixed `com.mojang.minecraftpe.MainActivity` (`processIntent` + `copyFromPickedFile` + `onPickFileSuccess`) to resolve SAF `DISPLAY_NAME`, stage into isolated `getCacheDir()` with a 256 KB buffer off the UI thread, and always invoke `nativeOnPickFileCanceled()` on error so in-game imports never hang.
  - Added `WorldImportReliabilityTest` (6 JVM tests).
- [x] **Bug 3 — Upstream `LiteLDev` Release Updater Elimination**:
  - Updated `GithubReleaseUpdater`, `MainActivity`, and `SettingsActivity` to target `ishikawamodz/bedrock-optimizer-android`, strip `-client`/`-host` flavor suffixes before SemVer comparison, silently ignore HTTP 404, select the matching flavor `.apk` asset, and remember Cancel dismissal for the session.
  - Added `GithubReleaseUpdaterTest` (3 JVM tests; total **356/356** passing per flavor).
- [x] **Package ID Rename, Complete Rebrand, Distinct Flavor Icons & Landscape Navbar Fix**:
  - Renamed product flavor `applicationId` to `com.bedrockoptimizer.client` (`0.4.1-client`) and `com.bedrockoptimizer.host` (`0.4.1-host`), preserving `namespace 'org.levimc.launcher'` and side-by-side `.fileprovider` authorities.
  - Rebranded user-facing strings across all 54 locale XML files + `launcher/resources/launcher/changelog.json` + backup directory path while preserving explicit Apache-2.0 upstream attribution to `LiteLDev/LeviLauncher-Android v1.7.8` in About, EULA notice body, `NOTICE`, and `launcher/NOTICE`.
  - Replaced inherited green-leaf icons with distinct vector adaptive icons & brand marks per flavor (emerald/cyan cube+bolt for `client`, amber/obsidian server cube for `host`).
  - Compacted `shell_navbar.xml`, moved the full edition pill badge to `activity_main.xml`'s Home hero card, and added natural-width fallback to `CenteredNavbarLayout.java` so all 5 tabs (`Launch`, `Download`, `Instances`, `About`, `Settings`) render unclipped on landscape phones.
  - Removed unused `com.discord` queries (`AndroidManifest.xml`) and ProGuard rule (`proguard-rules.pro`) and bumped version to `0.4.1`.

### Completed Earlier Milestones
- **Milestone L3A (`v0.4.0`, PR #5)**: Apache-2.0 dual-flavor `client` + `host` Android launcher APK foundation, Firebase/Crashlytics & private Discord SDK removal, `BundledOptimizerSync` + JVM unit tests, dual `-client`/`-host` `.levipack` packaging, optional deterministic signing, and 3-job CI.
- **Milestone L2A (`v0.3.0`, PR #4)**: Host manual `#000000` AMOLED blackout floating button + double-tap-to-wake (schema v4), instant wake pacer interrupt, clean telemetry transition resets, and zero-root read-only single-pass ARM64 `ADRP+ADD` engine xref resolver.
- **Milestone L1.1 (`v0.2.1`, PR #3)**: Host startup menu delay (`headless_delay_seconds`, schema v3), zero-strobe preview policy, and two-tier `Sodium+`/`BedrockTools` coexistence (`eglSwapBuffers` at `Lowest` priority).
- **Milestone L1 (`v0.2.0`, PR #2)**: Dynamic dual Vulkan/GLES Layer 1 hook engine, zero-alloc rolling frame telemetry, client hybrid frame pacer, ANR-safe host headless bypass + `#000000` blackout, and non-root Safe Mode reset.
- **Milestone L0 (`v0.1.0`, PR #1)**: Zero-hook native ARM64 foundation, portable C++20 core, typed config/schema v1, 2-strike boot-grace Safe Mode, read-only `/proc/self/maps` probe, POSIX `.levipack` packaging, and GitHub Actions CI.

### Upcoming Roadmap
- **Milestone L3B (`v0.5.0+`)**: Custom native Android floating OLED blackout overlay and JNI telemetry HUD bridge in the dual-flavor launcher.
- **Milestone L2B (`v0.5.0+`)**: Leverage real-device `data/engine_probe.json` findings for version-safe engine telemetry and targeted singleplayer/private-SMP optimizations guarded by Safe Mode and coexistence rules.
