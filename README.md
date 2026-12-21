# Bedrock Optimizer Android

A clean-room, Apache-2.0 licensed, performance-only native Android (`arm64-v8a`) C++20 mod **and dual-flavor Android launcher fork** (`Client Edition` + `Host Edition`) for Minecraft: Bedrock Edition, built on [LiteLDev/LeviLauncher-Android `v1.7.8`](https://github.com/LiteLDev/LeviLauncher-Android).

> **Honest Scope**: Bedrock Optimizer is strictly a **performance-only** engineering project intended for singleplayer worlds and private SMP servers. It includes zero gameplay modifications, zero cheats/exploits, and zero Google Play licensing or MSAL authentication bypasses.

## Current Milestone: `v0.4.1` (Milestone L3A.1 — Launch Blocker Fix, Reliable `.mcworld` Import, Updater/Rebrand & Distinct Flavor Icons)

Milestone L3A.1 stabilizes both standalone `.levipack` mod archives **and** two side-by-side installable `arm64-v8a` Android launcher APKs with `libbedrock_optimizer.so` pre-bundled and pre-configured per edition:

- **Two Side-by-Side Installable Launcher Flavors (`launcher/`)**:
  - **Bedrock Optimizer (`Client Edition`)**: `com.bedrockoptimizer.client` (`0.4.1-client`), emerald/cyan dark theme + geometric cube/bolt adaptive icon, `android:appCategory="game"`, pre-bundled with `"profile": "client"`.
  - **Bedrock Optimizer Host (`Host Edition`)**: `com.bedrockoptimizer.host` (`0.4.1-host`), amber/obsidian AMOLED theme + geometric server-cube adaptive icon, pre-bundled with `"profile": "host"` (`trigger_mode: "manual"`, `max_present_fps: 8`, `render_every_n_frames: 0`, `blackout_clear: true`, `double_tap_to_wake: true`, `show_blackout_button: true`).
  - Preserves upstream `namespace 'org.levimc.launcher'` for 100% JNI compatibility while scoping all `FileProvider` and init provider authorities to `${applicationId}.*` (`com.bedrockoptimizer.client.fileprovider` / `com.bedrockoptimizer.host.fileprovider`) so `client`, `host`, and official `org.levimc.launcher` coexist cleanly on Android 9–16.
- **Complete Native Library Closure & Privacy-First Stripping**:
  - Strips upstream `google-services`, `firebase-crashlytics`, `firebase-analytics`, launcher FCM push service, private `discord_partner_sdk.aar`, and unused `com.discord` queries.
  - Ships a clean-room Apache-2.0 `libdiscord_partner_sdk.so` ABI shim (`__emutls_get_address` + 536 no-op `Discord_*` entry points, 16 KB aligned, zero networking/telemetry) satisfying `libgxcore.so`'s `BIND_NOW` dependency so `NativeImageGuard` prepares `libc++_shared.so` and launches Minecraft cleanly on Android API 28–36.
- **Reliable `.mcworld` Import & Clean Rebrand**:
  - Aligns `WorldManager`, `ContentManager`, `IntentHandler`, `ResourcepackHandler`, and in-game SAF picker/intent handling with the active instance's isolated or shared `minecraftWorlds/` storage, unwraps wrapper-folder `.mcworld` archives, rejects zip-slip/invalid archives atomically, and routes release update checks exclusively to `ishikawamodz/bedrock-optimizer-android`.
- **Zero-Config Bundled Optimizer Sync (`BundledOptimizerSync`)**: Automatically stages `libbedrock_optimizer.so`, `manifest.json`, and `config/config.schema.json` into each instance's `mods/` folder, deduplicates by `entry == "libbedrock_optimizer.so"`, writes flavor-specific `config/config.json` only on first install (preserving user edits across launcher upgrades), and respects explicit user disable.
- **Layer 1 Native C++20 Mod (`core/`, `src/`)**:
  - Dynamic `dlopen(..., RTLD_NOLOAD | RTLD_LAZY)` + `dlsym` Vulkan & EGL/GLES hooks with zero graphics/`libminecraftpe.so` `DT_NEEDED` dependencies and zero `libminecraftpe.so` hooks.
  - Host manual `#000000` AMOLED blackout floating button + double-tap-to-wake (`< 1 ms` instant wake via `mWakeEpoch`), zero-strobe preview policy, two-tier `Sodium+` / `BedrockTools` coexistence, drift-free client frame pacing, zero-alloc rolling frame telemetry (`data/telemetry_snapshot.json`), 2-strike boot-grace Safe Mode with non-root reset, and zero-root read-only ARM64 `ADRP+ADD` engine xref probe (`data/engine_probe.json`).

## Roadmap

- **Phase A (Foundation & Layer 1 Graphics)**:
  - **L0 (`v0.1.0`)**: Zero-hook ARM64 skeleton, portable C++20 core + CTest, typed config/schema v1, 2-strike boot-grace Safe Mode, read-only Vulkan/GLES & coexistence probe, POSIX `.levipack` packaging, and CI.
  - **L1 (`v0.2.0`)**: Dynamic dual Vulkan/GLES Layer 1 hook engine, zero-alloc rolling frame telemetry, client hybrid frame pacer, ANR-safe host headless GPU bypass + `#000000` blackout, `Sodium+` yield guard, and non-root Safe Mode reset.
  - **L1.1 (`v0.2.1`)**: Host startup menu delay (`host.headless_delay_seconds`, schema v3), zero-strobe preview policy, and two-tier `Sodium+`/`BedrockTools` coexistence (`eglSwapBuffers` at `Lowest` priority).
- **Phase B (Host Controls & Engine Discovery)**:
  - **L2A (`v0.3.0`)**: Host manual `#000000` AMOLED blackout floating button + double-tap-to-wake (schema v4), instant wake pacer interrupt, clean telemetry transition resets, and zero-root read-only single-pass ARM64 `ADRP+ADD` engine xref resolver.
- **Phase C (Dual-Flavor Android Launcher)**:
  - **L3A (`v0.4.0`)**: Apache-2.0 dual-flavor `client` + `host` launcher APK foundation under `launcher/`, Firebase/Crashlytics removal, `BundledOptimizerSync` + JVM unit tests, dual `-client`/`-host` `.levipack` archives, optional deterministic signing, and 3-job CI.
  - **L3A.1 (`v0.4.1`)**: `NativeImageGuard` / `libgxcore.so` launch blocker fix via clean-room `libdiscord_partner_sdk.so` ABI shim, reliable `.mcworld` import (launcher + `IntentHandler` + in-game SAF picker), `GithubReleaseUpdater` repo/SemVer fix, `com.bedrockoptimizer.client`/`.host` package IDs, complete user-facing rebrand + distinct flavor icons, and unclipped landscape top navbar.
  - **L3B (`v0.5.0+`)**: Custom native Android floating OLED blackout overlay and JNI telemetry HUD bridge.

## Requirements

- **Host C++20 Tests**: CMake `3.22+`, Ninja, C++20 compiler (`g++` or `clang++`), Python 3
- **Android Mod & Dual-Flavor Launcher APKs**:
  - JDK `21`
  - Android SDK with **NDK `28.2.13676358`**, `platforms;android-28`, `platforms;android-35`, `platforms;android-36`, `build-tools;35.0.0`, `cmake;3.22.1`
  - Submodules initialized (`git submodule update --init --recursive`)

## Building & Testing

### 1. Host C++20 Unit Tests (8/8) & Dual-Profile Config Generator

```bash
cmake -S . -B build-host -G Ninja \
  -DBO_BUILD_HOST_TESTS=ON \
  -DBO_BUILD_ANDROID_MOD=OFF
cmake --build build-host
ctest --test-dir build-host --output-on-failure
./build-host/config_generator build-host/cfg-client --profile client
./build-host/config_generator build-host/cfg-host --profile host
```

### 2. Build Dual `arm64-v8a` `.levipack` Archives & Stage Launcher Assets

```bash
./scripts/package.sh --stage-launcher
(cd dist && sha256sum -c SHA256SUMS.txt)
```

Outputs in `dist/`:
- `dist/bedrock_optimizer-0.4.1-arm64-v8a-client.levipack`
- `dist/bedrock_optimizer-0.4.1-arm64-v8a-host.levipack`
- `dist/SHA256SUMS.txt`

### 3. Run Launcher JVM Unit Tests & Build Dual-Flavor APKs

```bash
git submodule update --init --recursive
(cd launcher && ./gradlew testClientDebugUnitTest testHostDebugUnitTest assembleClientDebug assembleHostDebug)
```

Optional deterministic signing is enabled automatically when `BO_KEYSTORE_PATH`, `BO_KEYSTORE_PASSWORD`, `BO_KEY_ALIAS`, and `BO_KEY_PASSWORD` are set in the environment.

## License & Attributions

Licensed under the [Apache License, Version 2.0](LICENSE). See [NOTICE](NOTICE) and [launcher/NOTICE](launcher/NOTICE) for full upstream attributions (`LiteLDev/LeviLauncher-Android v1.7.8`, `LiteLDev/preloader-android`, and `microsoft/libHttpClient`).
