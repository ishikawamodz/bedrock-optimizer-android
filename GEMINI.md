# GEMINI.md — Bedrock Optimizer Android Engineering Memory

## Project Identity & Scope

- **Repository**: `ishikawamodz/bedrock-optimizer-android`
- **Mod ID / Library**: `bedrock_optimizer` (`libbedrock_optimizer.so`)
- **Display Name**: `Bedrock Optimizer` (`Client Edition`) / `Bedrock Optimizer Host` (`Host Edition`)
- **Current Version**: `0.4.1` (Milestone L3A.1 — Fix `NativeImageGuard` Launch Blocker via Clean-Room `libdiscord_partner_sdk.so` ABI Shim, Fix `.mcworld` World Import (Launcher + Intent + In-Game SAF Picker), Fix Upstream `LiteLDev` Release Updater Across All Callers, Rename Package IDs to `com.bedrockoptimizer.client` & `com.bedrockoptimizer.host`, Complete User-Facing Rebrand + Distinct Flavor Vector Icons, and Fix Clipped Landscape Top Navbar; Config Schema `v4`)
- **License**: Apache-2.0 (100% clean-room; see `LICENSE`, `NOTICE`, and `launcher/NOTICE`)
- **Scope**: Performance-only native Android C++20 mod + dual-flavor Android launcher fork for Minecraft: Bedrock Edition. Zero cheats, zero gameplay exploits, zero licensing/MSAL bypasses. Honest singleplayer and private-SMP performance scope.

## Verified Upstream Pins & Dual-Flavor Launcher ABI Audit

- **`LiteLDev/LeviLauncher-Android` `v1.7.8`** (`50d3eb447d63e9665eb04de89e894fd39049664f`):
  - Forked cleanly under `launcher/` (`launcher/gradlew`, `launcher/settings.gradle`, `launcher/app/`, `launcher/minecraft/`, `launcher/pojav_controls/`).
  - Pinned git submodules in `.gitmodules`:
    - `launcher/app/src/main/cpp/preloader` -> `LiteLDev/preloader-android` at `cc08b40a31471d3e2dedb267f5f17b28da2b0604`
    - `launcher/app/src/main/cpp/libHttpClient` -> `microsoft/libHttpClient` at `f8ae1d9cf931d9d55542865eee395adca5bdbe41`
  - **JNI Namespace vs. Flavor `applicationId` Split**:
    - Preserves `namespace 'org.levimc.launcher'` and `package org.levimc.launcher...` so all `Java_org_levimc_launcher_*` C++ bindings in `libpreloader.so` (37 exports) and `libleviworld.so` (9 exports) resolve with zero `UnsatisfiedLinkError`.
    - Splits `applicationId` via Gradle `edition` product flavors:
      - `client`: `com.bedrockoptimizer.client`, `"Bedrock Optimizer"`, `versionName "0.4.1-client"`, emerald/cyan dark palette + cube/bolt vector adaptive icon, `android:appCategory="game"` + `android:isGame="true"`.
      - `host`: `com.bedrockoptimizer.host`, `"Bedrock Optimizer Host"`, `versionName "0.4.1-host"`, amber/obsidian AMOLED palette + server-cube vector adaptive icon, `android:isGame="false"`.
    - All provider `android:authorities` use `${applicationId}` / `context.getPackageName()` (`com.bedrockoptimizer.client.fileprovider` / `com.bedrockoptimizer.host.fileprovider`) so `client`, `host`, and official `org.levimc.launcher` install side-by-side cleanly on Android 9–16.
  - **Privacy, Clean-Room Stripping & `libgxcore.so` ABI Closure**:
    - Stripped `com.google.gms.google-services`, `com.google.firebase.crashlytics`, `firebase-analytics`, `LauncherNewsMessagingService`, private `discord_partner_sdk.aar`, unused `com.discord` queries/ProGuard rules, and `curseforge-debug-apikey.bin`. Local `xCrash` crash logs + `CrashActivity` preserved with zero third-party telemetry.
    - Builds a 100% clean-room Apache-2.0 `libdiscord_partner_sdk.so` ABI shim (`launcher/app/src/main/cpp/discord_stub/`, 16 KB aligned, zero networking/telemetry) exporting a POSIX `pthread_key_t` `__emutls_get_address` implementation + all 536 no-op `Discord_*` symbols so prebuilt `libgxcore.so` (`BIND_NOW`, `DT_NEEDED: libdiscord_partner_sdk.so`) loads cleanly for `NativeImageGuard`.
    - Preserved Google Play legitimate Minecraft install verification (`SKIP_PLAY_STORE_CHECK = false`) and MSAL authentication untouched.
- **`LiteLDev/preloader-android` Pinned Commit (`cc08b40a`)**:
  - Root `CMakeLists.txt` `FetchContent` archive SHA256: `7cde0b815f91e1d428f8164f1bd5ea802dc96a07f1e0705140539eaf4838cb7a`
  - Matches `v1.7.8` `struct pl::modmenu::ModuleInfo` layout (including `onKeybind`).
  - Android STL: `c++_shared`, page alignment `-Wl,-z,max-page-size=16384`, visibility `-fvisibility=hidden -fvisibility-inlines-hidden`, post-build `CMAKE_STRIP --strip-unneeded`.

## Architecture

```text
core/                                # Portable C++20 static library (bedrock_optimizer_core)
├── include/bo/Version.hpp           # Single source of truth: mod ID, version (0.4.1), schema v4
├── include/bo/Config.hpp            # Typed OptimizerConfig v4 aggregate, validation, JSON & schema
├── include/bo/SafeMode.hpp          # 2-strike boot-grace state machine + non-root manual reset
├── include/bo/MapsProbe.hpp         # Read-only /proc/self/maps parser, Vulkan/GLES & mod probe
├── include/bo/FrameTelemetry.hpp    # Zero-alloc 240-sample ring buffer + resetSamplesOnly()
├── include/bo/FramePacer.hpp        # Drift-free frame pacer (<= 250 ms cap, stall reset, spin finish)
├── include/bo/HeadlessPolicy.hpp    # Main/HWUI filter + manual/delay trigger & zero-strobe policy
├── include/bo/DoubleTapDetector.hpp # Deterministic primary-touch double-tap detector (<= 120 px)
├── include/bo/Arm64XrefResolver.hpp # Single-pass ELF64 AArch64 ADRP+ADD / ADR xref & prologue analyzer
└── src/*.cpp                        # Zero Android NDK / zero preloader-android dependencies
src/
├── main.cpp                         # PL_REGISTER_MOD registration
├── config_generator.cpp             # Host CLI emitting canonical client/host config.json & schema
├── hooks/GraphicsHooks.*            # Dynamic dlopen(RTLD_NOLOAD)+dlsym Vulkan/EGL/GLES L1 hooks
├── host/HostControls.*              # Floating AMOLED Blackout button (NativeMod::getId()) + wake
├── engine/EngineProbeRunner.*       # Zero-root read-only PROT_READ mmap -> data/engine_probe.json
└── mod/BedrockOptimizerMod.*        # Exception-safe lifecycle + unified joinable CV worker
launcher/                            # Apache-2.0 dual-flavor launcher fork (LeviLauncher v1.7.8)
├── app/build.gradle                 # edition flavors (com.bedrockoptimizer.client/.host), BO_KEYSTORE signing
├── app/src/client/                  # Client manifest (appCategory=game), emerald/cyan palette, icons & strings
├── app/src/host/                    # Host manifest, amber/obsidian AMOLED palette, icons & strings
├── app/src/main/cpp/discord_stub/   # Clean-room libdiscord_partner_sdk.so ABI shim (__emutls_get_address + 536 no-op stubs)
├── app/src/main/java/.../mods/
│   └── BundledOptimizerSync.java    # Zero-config bundled_mod sync, dedup, config preservation
├── app/src/test/.../                # JUnit tests (356/356 per flavor: BundledOptimizerSync, WorldImportReliability, GithubReleaseUpdater, etc.)
├── app/src/main/cpp/preloader       # Submodule: LiteLDev/preloader-android @ cc08b40a
├── app/src/main/cpp/libHttpClient   # Submodule: microsoft/libHttpClient @ f8ae1d9c
├── minecraft/ & pojav_controls/     # Upstream launcher library modules (with fixed SAF/content:// world import)
└── NOTICE                           # Full Apache-2.0 upstream & submodule attribution
tests/                               # Host CTest unit suite (8 tests, -Wall -Wextra -Wpedantic -Werror)
scripts/package.sh                   # Builds dual -client/-host .levipacks + optional --stage-launcher
.github/workflows/ci.yml             # 3-job CI: host-tests, android-arm64-package, launcher-dual-flavor-apk (+ native closure audit)
```

## Non-Negotiable Guardrails

1. **Apache-2.0 Clean-Room Only**: Never copy or inspect `LiteLDev/LeviOptimize` (GPL-3.0) or any GPL/AGPL code. Zero JS add-on monorepo bleed.
2. **Public SDK Headers Only**: Include only public `<pl/...>` headers from `preloader-android/include` in our native mod.
3. **Pinned Toolchain & ABI**: JDK `21`, Android NDK `28.2.13676358`, CMake `3.22.1` (`3.22+`), Ninja, Android API `28` min / `35` target / `36` compile, `arm64-v8a` ONLY, `ANDROID_STL=c++_shared`, C++20.
4. **JNI Namespace Preservation & Side-by-Side Install**: Always keep `namespace 'org.levimc.launcher'` in `launcher/app/build.gradle` and never hardcode `org.levimc.launcher` in provider `android:authorities` or `FileProvider.getUriForFile(...)`.
5. **Firebase-Free & Zero License Bypass**: Never re-add `google-services`, `firebase-crashlytics`, `firebase-analytics`, or private binary SDKs to `launcher/app/`. Never bypass Google Play Minecraft installation verification or MSAL auth.
6. **Layer 1 Graphics Discipline & Zero `libminecraftpe.so` Hooks**: Never link `libEGL.so`, `libGLESv2.so`, `libGLESv3.so`, `libvulkan.so`, or `libminecraftpe.so` (`DT_NEEDED`); resolve all graphics symbols dynamically via `dlopen(..., RTLD_NOLOAD | RTLD_LAZY)` + `dlsym`. Never hook `glViewport`.
7. **Dual Vulkan/GLES & Two-Tier Coexistence**: Yield all `glDraw*` hooks and disable GL blackout mutation when `Sodium+` or `BedrockTools` is detected while keeping `eglSwapBuffers` at `HookPriority::Lowest` and Vulkan hooks active.
8. **Input, Floating Button & Instant Wake Safety**: Gate `pl::input` callbacks behind `mInputActive`, never consume touches when blackout is off, and interrupt `mPacerCv` via pre-captured `mWakeEpoch` on wake. Write final `telemetry_snapshot.json` in `disable()` BEFORE `HostControls::shutdown()`.
9. **2-Strike Boot-Grace Safe Mode & Non-Root Reset**: Increment strikes atomically on `load()`, clear after `boot_grace_seconds` or clean shutdown, auto-reset on version upgrade, and support `safe_mode.reset_strikes_now`.
10. **Clean Git Hygiene**: Never commit generated `launcher/app/src/*/assets/bundled_mod/`, `.apk`, `.levipack`, or Gradle build dirs; keep upstream `launcher/app/src/main/jniLibs/arm64-v8a/*.so` tracked.

## Build & Verification Commands

### Host C++20 Build, 8/8 CTest & Dual-Profile Config Generator
```bash
cmake -S . -B build-host -G Ninja -DBO_BUILD_HOST_TESTS=ON -DBO_BUILD_ANDROID_MOD=OFF
cmake --build build-host
ctest --test-dir build-host --output-on-failure
./build-host/config_generator build-host/cfg-client --profile client
./build-host/config_generator build-host/cfg-host --profile host
```

### Android ARM64 Dual `.levipack` Build & Launcher Asset Staging
```bash
bash -n scripts/package.sh
./scripts/package.sh --stage-launcher
(cd dist && sha256sum -c SHA256SUMS.txt)
```

### Dual-Flavor Launcher JVM Unit Tests & ARM64 APKs
```bash
(cd launcher && ./gradlew testClientDebugUnitTest testHostDebugUnitTest assembleClientDebug assembleHostDebug)
```
