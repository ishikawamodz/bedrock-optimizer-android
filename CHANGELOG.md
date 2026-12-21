# Changelog

All notable changes to Bedrock Optimizer Android are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.4.1] - 2026-12-21

### Fixed
- **Milestone L3A.1 — `NativeImageGuard` Launch Blocker, `.mcworld` World Import Reliability, Updater/Rebrand, Package ID Rename & Unclipped Landscape Navbar**:
  - **`NativeImageGuard` Launch Blocker (`Failed to prepare libc++_shared.so`)**:
    - Resolved the exact root cause where prebuilt `libgxcore.so` (`BIND_NOW`) declared `DT_NEEDED: libdiscord_partner_sdk.so` and imported 536 `Discord_*` symbols plus `__emutls_get_address` after `discord_partner_sdk.aar` was stripped in L3A.
    - Added a 100% clean-room Apache-2.0 `libdiscord_partner_sdk.so` ABI shim (`launcher/app/src/main/cpp/discord_stub/`, 16 KB aligned, zero networking/telemetry) providing a spec-compliant POSIX `pthread_key_t` `__emutls_get_address` implementation and all 536 no-op `Discord_*` entry points.
    - Updated `NativeBridgeHelper` and `NativeImageGuard` to capture and include the actual `Throwable` class and message on any library load failure.
    - Added an automated `lib/arm64-v8a/` `AArch64` + `DT_NEEDED` + `libgxcore.so` symbol closure check to `.github/workflows/ci.yml`.
  - **`.mcworld` World Import Reliability (Launcher + `IntentHandler` + In-Game SAF Picker)**:
    - Aligned `WorldManager.setCurrentVersion()` and `ContentManager.setCurrentVersion()` with the active instance's isolated or shared `minecraftWorlds/` directory via `LauncherStorage.getActiveWorldsDir()`.
    - Hardened `ContentArchive.importWorldArchive()` and `MinecraftImportArchive` to support both flat-root and wrapper-folder `.mcworld` archives, skip `__MACOSX/` metadata, reject zip-slip and invalid archives missing `level.dat` atomically, and prevent clobbering existing worlds.
    - Updated `IntentHandler` + `ResourcepackHandler` to preserve `FLAG_GRANT_READ_URI_PERMISSION`, import `.mcworld`/`.mctemplate` intents directly into the active instance's `minecraftWorlds/` folder when Minecraft is not running, and stage pack intents cleanly before launch.
    - Fixed `com.mojang.minecraftpe.MainActivity` (`processIntent`, `copyFromPickedFile`, `onPickFileSuccess`, `onActivityResult`) to resolve SAF `DISPLAY_NAME`, use isolated `getCacheDir()` with a 256 KB streaming buffer off the UI thread, and invoke `nativeOnPickFileCanceled()` on error so in-game imports never hang on `"World import started..."`.
    - Added `WorldImportReliabilityTest` (6 JVM tests).
  - **Upstream `LiteLDev` Release Updater Elimination**:
    - Pointed `GithubReleaseUpdater`, `MainActivity`, and `SettingsActivity` strictly to `ishikawamodz/bedrock-optimizer-android`, normalized `-client`/`-host` flavor suffixes before SemVer comparison, treated HTTP 404 silently, selected the matching flavor `.apk` asset, and suppressed repeat launch popups after tapping `Cancel` within the same session.
    - Added `GithubReleaseUpdaterTest` (3 JVM tests).
  - **Clipped Landscape Top Navbar**:
    - Compacted `shell_navbar.xml` brand mark (`BedrockOpt` / `BedrockHost`), moved the full `Client Edition` / `Host Edition` pill badge to `activity_main.xml`'s Home hero card, and added graceful natural-width fallback to `CenteredNavbarLayout.java` so all 5 tabs (`Launch`, `Download`, `Instances`, `About`, `Settings`) render unclipped on landscape phones.

### Changed
- **Package IDs Renamed**: Updated product flavors to `com.bedrockoptimizer.client` (`0.4.1-client`) and `com.bedrockoptimizer.host` (`0.4.1-host`) while preserving `namespace 'org.levimc.launcher'` and side-by-side `.fileprovider` authorities.
- **Complete User-Facing Rebrand & Distinct Flavor Vector Icons**:
  - Replaced user-facing `"LeviLauncher"` / `"Levi Launcher"` strings across all 54 locale XML files, `launcher/resources/launcher/changelog.json`, `DownloadCreatorNotice`, and `InstanceBackupManager` backup folder path while keeping explicit Apache-2.0 upstream attribution to `LiteLDev/LeviLauncher-Android v1.7.8` in About, EULA notice body, `NOTICE`, and `launcher/NOTICE`.
  - Replaced inherited green-leaf adaptive icons with distinct clean vector adaptive icons and brand marks per flavor (emerald/cyan cube+bolt for `client`; amber/obsidian server block for `host`).
- **Hygiene & Version Bump**: Removed unused `com.discord` queries (`AndroidManifest.xml`) and ProGuard keep rule (`proguard-rules.pro`); bumped version consistently to `0.4.1`.

## [0.4.0] - 2026-12-21

### Added
- **Milestone L3A — Apache-2.0 Dual-Flavor Android Launcher APK Foundation (`client` + `host`), Zero-Config Bundled Mod Sync & Dual `.levipack` Packaging**:
  - **Dual-Flavor Android Launcher (`launcher/`)** based on `LiteLDev/LeviLauncher-Android v1.7.8` (Apache-2.0) with pinned git submodules (`preloader-android` `cc08b40a` and `microsoft/libHttpClient` `f8ae1d9c`):
    - Preserves `namespace 'org.levimc.launcher'` so all `Java_org_levimc_launcher_*` JNI bindings resolve cleanly while splitting Gradle `edition` product flavors (`client` and `host`, later renamed to `com.bedrockoptimizer.client` and `com.bedrockoptimizer.host` in `v0.4.1`).
    - Side-by-side installable alongside official `org.levimc.launcher` (all merged provider authorities use `${applicationId}.*`).
    - Stripped `google-services`, `firebase-crashlytics`, `firebase-analytics`, `LauncherNewsMessagingService`, and private `discord_partner_sdk.aar` while keeping local `xCrash` crash logs, Google Play Minecraft install verification, and MSAL authentication intact.
    - Added navbar `Client Edition` / `Host Edition` badge, flavor-default accent colors in `PersonalizationManager`, clear Apache-2.0 attribution in the About screen + `launcher/NOTICE`, and optional deterministic signing via `BO_KEYSTORE_*` environment variables.
  - **Zero-Config `BundledOptimizerSync` + JVM Unit Tests**:
    - Automatically syncs `assets/bundled_mod/{libbedrock_optimizer.so, manifest.json, config/config.schema.json}` into each instance's `mods/` directory, deduplicating by `entry == "libbedrock_optimizer.so"`, writing pre-baked flavor `config/config.json` only on first install (preserving user edits on upgrade), and respecting explicit user disable in `mods_config.json`.
    - Added `BundledOptimizerSyncTest` (6 tests) verified alongside the full upstream launcher JVM unit test suite (347/347 passing per flavor).
  - **Dual-Profile `config_generator` & `scripts/package.sh --stage-launcher`**:
    - `config_generator` now supports `--profile client|host` emitting validated client or pre-baked host defaults (`trigger_mode: "manual"`, `max_present_fps: 8`, `render_every_n_frames: 0`, `blackout_clear: true`, `double_tap_to_wake: true`, `show_blackout_button: true`).
    - `scripts/package.sh` now produces both `bedrock_optimizer-0.4.0-arm64-v8a-client.levipack` and `bedrock_optimizer-0.4.0-arm64-v8a-host.levipack` + `SHA256SUMS.txt` and supports `--stage-launcher` to populate `launcher/app/src/{client,host}/assets/bundled_mod/`.
  - **3-Job GitHub Actions CI (`.github/workflows/ci.yml`)**:
    - Added `launcher-dual-flavor-apk` job building and verifying both `arm64-v8a` APKs (`aapt2` badging/manifest/authority checks, `llvm-readelf` AArch64 + 16 KB alignment checks, embedded `client`/`host` profile checks) and uploading `bedrock-optimizer-launcher-apks` alongside `bedrock-optimizer-arm64-v8a`.

### Fixed
- `HostControls.cpp`: Pass `NativeMod::current()->getId()` (with fallback to `kModId`) to `.modId(...)` and remove `.hideInHudEditor(true)`.
- `BedrockOptimizerMod.cpp`: Write final `telemetry_snapshot.json` in `disable()` before `HostControls::instance().shutdown(logger)` so active rolling FPS samples are preserved on shutdown.
- `NOTICE`: Updated `preloader-android` attribution to commit `cc08b40a31471d3e2dedb267f5f17b28da2b0604` and added `LiteLDev/LeviLauncher-Android v1.7.8` and `microsoft/libHttpClient` attributions.

## [0.3.0] - 2026-12-20

### Added
- **Milestone L2A — Host Manual `#000000` AMOLED Blackout Controls, Instant Wake & Zero-Root Read-Only ARM64 Engine Xref Resolver**:
  - **Config Schema `v4`** with smooth `v1/v2/v3 -> v4` upgrade compatibility:
    - `host.trigger_mode` (`"manual"` default, or `"delay"`): Keeps menus and worlds 100% visible until explicitly toggled via the AMOLED Blackout button (`"manual"`), or preserves the L1.1 `headless_delay_seconds` countdown (`"delay"`).
    - `host.double_tap_to_wake` (default `true`), `host.double_tap_window_ms` (default `400`, clamped `[150, 1000]`), and `host.show_blackout_button` (default `true`).
    - `diagnostics.dump_engine_probe` (default `true`): Runs the read-only ARM64 xref probe once after boot grace and writes `data/engine_probe.json`.
  - **Floating AMOLED Blackout Button & Double-Tap-to-Wake (`src/host/HostControls`, `core/DoubleTapDetector`)**:
    - Registers an enabled parent ModMenu module (`bedrock_optimizer.host_blackout`) with an in-drawer toggle and a Click-behavior floating button (`OLED`) via verified `<pl/ModMenu.hpp>` APIs so the button never desyncs after double-tap wake.
    - Registers a `<pl/Input.hpp>` touch listener strictly gated behind `std::atomic<bool> mInputActive{false}` that never consumes normal gameplay touches when blackout is off and wakes instantly on a primary-pointer double-tap (`<= 120 px`).
  - **Race-Free Instant Wake Pacer Interrupt & Clean Telemetry Transition Reset (`GraphicsHooks`, `FrameTelemetry`)**:
    - Exiting blackout interrupts `mPacerCv` via a pre-captured `mWakeEpoch` (`< 1 ms` wake) and calls `FrameTelemetry::resetSamplesOnly()` to clear stale host-cadence frametime deltas while preserving cumulative presents and skipped draw totals.
    - Added `host_trigger_mode` and `manual_blackout_requested` to `TelemetrySnapshot`, `telemetry_snapshot.json`, and `logcat` summaries.
  - **Zero-Root Read-Only Single-Pass ARM64 `ADRP+ADD` Engine Xref Resolver (`core/Arm64XrefResolver`, `src/engine/EngineProbeRunner`)**:
    - Maps `libminecraftpe.so` read-only via `O_RDONLY` + `mmap(PROT_READ, MAP_PRIVATE)` with RAII `munmap`/`close` (zero `libminecraftpe.so` hooks or hardcoded offsets), scans `.rodata` + `.text` in a single pass with per-register clobber invalidation, resolves `ADRP+ADD` (including `sh=1`) and `ADR` xrefs, walks backward for AArch64 Clang/LLVM function prologues, performs bounded keyword string discovery, and writes `data/engine_probe.json` atomically.
  - **Expanded Host CTest Suite (8/8)**: Added `test_double_tap_detector` and `test_arm64_xref_resolver` plus v4 config, manual/delay policy, and transition telemetry reset tests.

### Changed
- Updated `preloader-android` `FetchContent` pin in `CMakeLists.txt` to LeviLauncher `v1.7.8`'s exact submodule commit `cc08b40a31471d3e2dedb267f5f17b28da2b0604` (SHA256-verified archive) to match `pl::modmenu::ModuleInfo`'s `onKeybind` ABI layout.

## [0.2.1] - 2026-12-20

### Added
- **Milestone L1.1 — Host Startup Menu Delay, Zero-Strobe Preview Policy & Two-Tier Coexistence**:
  - **Config Schema `v3`** with smooth `v1/v2 -> v3` upgrade compatibility:
    - `host.headless_delay_seconds` (default `30`, clamped `[0, 300]`): Delays host draw bypass and `#000000` blackout until after the first eligible game present plus the configured delay window, keeping menus and world loading responsive.
  - **Two-Tier `Sodium+` / `BedrockTools` Coexistence**:
    - When `coexistence.yield_gles_hooks` is active, yields all intrusive `glDraw*` hooks and disables GL blackout state mutation while keeping `eglSwapBuffers` attached at `pl::memory::HookPriority::Lowest` for read-only FPS / 1% low telemetry and client frame pacing.
  - **Granular Hook & Delay Telemetry**:
    - Added `egl_swap_hook_active`, `gles_draw_hooks_active`, and `headless_delay_remaining_seconds` to `TelemetrySnapshot`, `telemetry_snapshot.json`, `logcat` telemetry summaries, and startup/late-attach logs.

### Fixed
- **Zero-Strobe Preview Policy**: Disabled `#000000` blackout clears whenever `host.render_every_n_frames > 0` so periodic `scrcpy` preview frames no longer flash black between previews (pure `#000000` blackout runs only when `render_every_n_frames == 0`).
- **Frame-0 Menu Freeze Prevention**: `GraphicsHooks::install()` evaluates Frame 0 with `elapsed = -1` and tracks `mFirstEligiblePresentNs` atomically via `compare_exchange_strong` (reset on `install()`/`uninstall()`), ensuring `mBypassDrawsActive` and `mBlackoutClearActive` start `false` whenever `headless_delay_seconds > 0`.

## [0.2.0] - 2026-12-20

### Added
- **Milestone L1 — Layer 1 Dual Vulkan/GLES Hooks, Frame Telemetry, Hybrid Pacer & Host Headless Mode**:
  - **Config Schema `v2`** with smooth `v1 -> v2` upgrade compatibility:
    - `safe_mode.reset_strikes_now`: One-shot non-root Safe Mode boot-strike reset trigger (clears `safe_mode_state.json` on launch and resets itself to `false`).
    - `client` (`target_fps`, `precise_pacing`): Client hybrid frame pacer (`0` uncapped or clamped `[20, 120]` with optional sub-ms spin finish).
    - `host` (`headless_render_bypass`, `blackout_clear`, `max_present_fps`, `render_every_n_frames`): ANR-safe headless draw bypass, `#000000` AMOLED blackout clear, `[4, 30]` FPS present cadence, and optional periodic `scrcpy` preview frames.
    - `telemetry` (`enabled`, `snapshot_interval_seconds`, `log_summary_interval_seconds`): Periodic atomic `data/telemetry_snapshot.json` snapshots and concise `logcat` telemetry summaries.
  - **Portable Core Modules (`core/`)**:
    - `FrameTelemetry`: Thread-safe, zero-allocation 240-sample rolling ring buffer computing `avg_fps`, `one_percent_low_fps`, `avg_frame_ms`, `p95_frame_ms`, `p99_frame_ms`, `max_frame_ms`, skipped draw counts, preview frame counts, active backend, and render thread name.
    - `FramePacer`: Deterministic drift-free frame pacer with stall reset (`> 2 * frame_interval`) and hard `250 ms` maximum single-frame wait invariant.
    - `HeadlessPolicy`: Deterministic thread eligibility filter rejecting Android main UI (`tid == pid`) and HWUI (`"RenderThread"`) plus host frame action selection.
    - `SafeModeController::resetStrikesManually(...)`: Atomic non-root Safe Mode strike reset helper.
  - **Dynamic Layer 1 Graphics Hook Engine (`src/hooks/GraphicsHooks`)**:
    - Uses verified `preloader-android` `0.2.3` public `<pl/memory/Hook.hpp>` (`pl::memory::hook` / `pl::memory::unhook` / `HookHandle`) and dynamic `dlopen(RTLD_NOLOAD | RTLD_LAZY)` + `dlsym` resolution with zero `DT_NEEDED` graphics dependencies and zero `libminecraftpe.so` hooks or offsets.
    - **Vulkan**: Intercepts `vkGetDeviceProcAddr`, `vkGetInstanceProcAddr`, and exported `vkQueuePresentKHR`; wraps `vkQueuePresentKHR`, `vkCmdDraw*`, `vkCreateRenderPass*`, `vkDestroyRenderPass`, and `vkCmdBeginRenderPass*`. Tracks `VkRenderPass -> hasColorAttachment` and checks `VK_SUBPASS_CONTENTS_INLINE` before issuing `vkCmdClearAttachments`.
    - **OpenGL ES / EGL**: Yields all EGL/GLES hooks automatically when `coexistence.yield_gles_hooks` is active (e.g., `libbedrock_sodium.so`), while allowing Vulkan hooks to attach cleanly. Performs full 4-state GL save/restore (`GL_DRAW_FRAMEBUFFER_BINDING`, `GL_COLOR_CLEAR_VALUE`, `GL_COLOR_WRITEMASK`, `GL_SCISSOR_TEST`) around FBO 0 `#000000` clears.
    - **ANR-Safe Pacing & Unified Worker**: Slices pacing waits `<= 20 ms` with CV wakeup on shutdown, performs one-time idempotent post-grace late-attach if graphics libraries load lazily, and uses a single joinable CV-cancellable diagnostics worker thread.
  - **Expanded Host CTest Suite (6/6)**: Added `test_frame_telemetry`, `test_frame_pacer`, and `test_headless_policy`, plus v2 config and manual Safe Mode reset coverage.

### Changed
- `scripts/package.sh` now derives `MOD_VERSION` directly from `CMakeLists.txt` and enforces `AArch64`, 16 KB `PT_LOAD` alignment on every `LOAD` segment, `PLGetModRegistration` export, zero graphics/`libminecraftpe.so` `DT_NEEDED` entries, and dynamic symbol hygiene.

## [0.1.0] - 2026-12-20

### Added
- **Milestone L0 Foundation (Zero-Hook Native ARM64 Mod Skeleton)**:
  - Portable C++20 core library (`bedrock_optimizer_core`) with zero Android NDK or `preloader-android` dependencies.
  - Typed `OptimizerConfig` schema (`version`, `enabled`, `profile`, `safe_mode`, `diagnostics`, `coexistence`), deterministic clamping/normalization, JSON serialization, and JSON Schema generation.
  - Atomic 2-strike boot-grace Safe Mode state machine (`safe_mode_state.json`) with automatic version-upgrade reset, corrupt-state recovery, and 10-second boot-grace strike clearing (preventing Android Recents `SIGKILL` false trips).
  - Read-only `/proc/self/maps` probe detecting `libminecraftpe.so`, Vulkan (`libvulkan.so`), OpenGL ES (`libGLESv3.so`, `libGLESv2.so`, `libEGL.so`), and co-loaded companion mods (`Sodium+`, `BedrockTools`, `LeviOptimize`), outputting an atomic `data/probe_report.json` snapshot after boot grace.
  - Exception-safe `BedrockOptimizerMod` lifecycle (`load`, `enable`, `disable`, `unload`) registered via `PL_REGISTER_MOD` against `preloader-android` `0.2.3`, with a joinable `std::condition_variable`-cancellable boot-grace worker.
  - Host `config_generator` CLI and CTest unit test suite (`test_config`, `test_safe_mode`, `test_maps_probe`) built with `-Wall -Wextra -Wpedantic -Werror`.
  - POSIX packaging script (`scripts/package.sh`) producing `arm64-v8a` `.levipack` archives with automated `AArch64` ELF, `PLGetModRegistration` export, zero-hook symbol, and `SHA256SUMS.txt` verification.
  - GitHub Actions CI workflow (`.github/workflows/ci.yml`) for host unit tests and Android `arm64-v8a` `.levipack` builds.
