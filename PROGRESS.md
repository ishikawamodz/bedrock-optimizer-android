# PROGRESS.md — Bedrock Optimizer Android

## Current Status: Milestone L3A (`v0.4.0` — Apache-2.0 Dual-Flavor Android Launcher APK Foundation, Zero-Config Bundled Optimizer Sync & Dual `.levipack` CI) — Complete

### Verified Upstream Pins & Submodules
- **`LiteLDev/LeviLauncher-Android` `v1.7.8`** (`50d3eb447d63e9665eb04de89e894fd39049664f`):
  - Forked cleanly under `launcher/` with Firebase Analytics, Firebase Crashlytics, `google-services`, `LauncherNewsMessagingService`, and LiteLDev's private Discord Social SDK AAR stripped.
  - Preserves `namespace 'org.levimc.launcher'` so all 37 `libpreloader.so` and 9 `libleviworld.so` `Java_org_levimc_launcher_*` JNI symbols resolve cleanly.
- **Pinned Git Submodules (`.gitmodules`)**:
  - `launcher/app/src/main/cpp/preloader` -> `LiteLDev/preloader-android` @ `cc08b40a31471d3e2dedb267f5f17b28da2b0604`
  - `launcher/app/src/main/cpp/libHttpClient` -> `microsoft/libHttpClient` @ `f8ae1d9cf931d9d55542865eee395adca5bdbe41`
- **Toolchain**: JDK `21`, Android NDK `28.2.13676358`, CMake `3.22.1`, Ninja, `arm64-v8a` only, API `28` min / `35` target / `36` compile, `c++_shared`, 16 KB `PT_LOAD` alignment (`0x4000`).

### Milestone L3A (`v0.4.0`) Deliverables
- [x] **Root Native Mod L2A Polish & Dual-Profile Packaging (`core/`, `src/`, `scripts/`, `NOTICE`)**:
  - Bumped `core/include/bo/Version.hpp` and `CMakeLists.txt` to `0.4.0`.
  - Updated `HostControls.cpp` to pass `NativeMod::current()->getId()` (fallback `kModId`) to `.modId(...)` and removed `.hideInHudEditor(true)`.
  - Fixed `BedrockOptimizerMod::disable()` ordering to write the final `telemetry_snapshot.json` BEFORE calling `HostControls::instance().shutdown(logger)`.
  - Extended `src/config_generator.cpp` with `--profile client|host` emitting validated pre-baked client or host (`trigger_mode: "manual"`, `max_present_fps: 8`, `render_every_n_frames: 0`, `blackout_clear: true`, `double_tap_to_wake: true`, `show_blackout_button: true`) configs.
  - Extended `scripts/package.sh` to emit both `bedrock_optimizer-0.4.0-arm64-v8a-client.levipack` and `bedrock_optimizer-0.4.0-arm64-v8a-host.levipack` + `SHA256SUMS.txt` and added `--stage-launcher` to stage `launcher/app/src/{client,host}/assets/bundled_mod/`.
- [x] **Apache-2.0 Dual-Flavor Launcher Fork (`launcher/`)**:
  - Split `edition` product flavors (`client` -> `io.github.ishikawamodz.bedrockoptimizer.client` / `"Bedrock Optimizer"` / `0.4.0-client`, emerald/cyan dark branding, `android:appCategory="game"`; `host` -> `io.github.ishikawamodz.bedrockoptimizer.host` / `"Bedrock Optimizer Host"` / `0.4.0-host`, amber/obsidian AMOLED branding).
  - Verified all merged provider `android:authorities` use `${applicationId}.*` for clean side-by-side install alongside official `org.levimc.launcher`.
  - Added navbar `Client Edition` / `Host Edition` pill badge, flavor-specific default accent in `PersonalizationManager`, clear Apache-2.0 upstream attribution in the About screen + `launcher/NOTICE`, and optional deterministic signing via `BO_KEYSTORE_*` environment variables.
- [x] **Zero-Config Bundled Optimizer Mod Sync & JVM Unit Tests (`BundledOptimizerSync.java`, `BundledOptimizerSyncTest.java`)**:
  - Wired into `LauncherApplication`, `ModManager.setCurrentVersion()`, and `MinecraftRuntimePreparer.prepare()`.
  - Deduplicates by `entry == "libbedrock_optimizer.so"`, atomically syncs binary/manifest/schema on fresh install or version change, writes pre-baked `config/config.json` only when absent (preserving user edits across upgrades), and auto-enables on first install while respecting explicit user disable.
  - Verified **347/347** Gradle JVM unit tests passing on both `client` and `host` flavors (including 6/6 `BundledOptimizerSyncTest`) alongside **8/8** host C++20 CTests.
- [x] **3-Job GitHub Actions CI (`.github/workflows/ci.yml`)**:
  - Updated all checkouts to `submodules: recursive`.
  - `host-tests`: 8/8 CTest + dual-profile `config_generator` JSON validation.
  - `android-arm64-package`: Dual `-client` + `-host` `.levipack` build, ELF/16 KB/`DT_NEEDED` audit, `SHA256SUMS.txt` upload (`bedrock-optimizer-arm64-v8a`).
  - `launcher-dual-flavor-apk`: JDK 21 + Android SDK/NDK/CMake setup, `./scripts/package.sh --stage-launcher`, Gradle dual-flavor unit tests, `assembleClientDebug assembleHostDebug`, `aapt2`/`llvm-readelf` APK verification, and artifact upload (`bedrock-optimizer-launcher-apks`).

### Completed Earlier Milestones
- **Milestone L2A (`v0.3.0`, PR #4)**: Host manual `#000000` AMOLED blackout floating button + double-tap-to-wake (schema v4), instant wake pacer interrupt, clean telemetry transition resets, and zero-root read-only single-pass ARM64 `ADRP+ADD` engine xref resolver.
- **Milestone L1.1 (`v0.2.1`, PR #3)**: Host startup menu delay (`headless_delay_seconds`, schema v3), zero-strobe preview policy, and two-tier `Sodium+`/`BedrockTools` coexistence (`eglSwapBuffers` at `HookPriority::Lowest`).
- **Milestone L1 (`v0.2.0`, PR #2)**: Dynamic dual Vulkan/GLES Layer 1 hook engine, zero-alloc rolling frame telemetry, client hybrid frame pacer, ANR-safe host headless bypass + `#000000` blackout, and non-root Safe Mode reset.
- **Milestone L0 (`v0.1.0`, PR #1)**: Zero-hook native ARM64 foundation, portable C++20 core, typed config/schema v1, 2-strike boot-grace Safe Mode, read-only `/proc/self/maps` probe, POSIX `.levipack` packaging, and GitHub Actions CI.

### Upcoming Roadmap
- **Milestone L3B (`v0.4.1+`)**: Custom native Android floating OLED blackout overlay, JNI telemetry HUD bridge, and `.mcworld` scoped-storage import fix in the dual-flavor launcher.
- **Milestone L2B (`v0.5.0+`)**: Leverage real-device `data/engine_probe.json` findings for version-safe engine telemetry and targeted singleplayer/private-SMP optimizations guarded by Safe Mode and coexistence rules.
