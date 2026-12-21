# Bedrock Optimizer Android

A clean-room, Apache-2.0 licensed, performance-only native Android (`arm64-v8a`) C++20 mod **and dual-flavor Android launcher fork** (`Client Edition` + `Host Edition`) for Minecraft: Bedrock Edition, built on [LiteLDev/LeviLauncher-Android `v1.7.8`](https://github.com/LiteLDev/LeviLauncher-Android).

> **Honest Scope**: Bedrock Optimizer is strictly a **performance-only** engineering project intended for singleplayer worlds and private SMP servers. It includes zero gameplay modifications, zero cheats/exploits, and zero Google Play licensing or MSAL authentication bypasses.

## Current Milestone: `v0.4.0` (Milestone L3A — Dual-Flavor Android Launcher APK Foundation + Zero-Config Bundled Optimizer)

Milestone L3A ships both standalone `.levipack` mod archives **and** two side-by-side installable `arm64-v8a` Android launcher APKs with `libbedrock_optimizer.so` pre-bundled and pre-configured per edition:

- **Two Side-by-Side Installable Launcher Flavors (`launcher/`)**:
  - **Bedrock Optimizer (`Client Edition`)**: `io.github.ishikawamodz.bedrockoptimizer.client` (`0.4.0-client`), emerald/cyan dark theme, `android:appCategory="game"`, pre-bundled with `"profile": "client"`.
  - **Bedrock Optimizer Host (`Host Edition`)**: `io.github.ishikawamodz.bedrockoptimizer.host` (`0.4.0-host`), amber/obsidian AMOLED theme, pre-bundled with `"profile": "host"` (`trigger_mode: "manual"`, `max_present_fps: 8`, `render_every_n_frames: 0`, `blackout_clear: true`, `double_tap_to_wake: true`, `show_blackout_button: true`).
  - Preserves upstream `namespace 'org.levimc.launcher'` for 100% JNI compatibility while scoping all `FileProvider` and init provider authorities to `${applicationId}.*` so `client`, `host`, and official `org.levimc.launcher` coexist cleanly on Android 9–16.
- **Privacy-First Telemetry Removal**: Strips upstream `google-services`, `firebase-crashlytics`, `firebase-analytics`, launcher FCM push service, and private Discord Social SDK AAR. Local `xCrash` crash capture and Google Play / MSAL verification remain intact.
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
  - **L3B (`v0.4.1+`)**: Custom native Android floating OLED overlay, JNI telemetry bridge, and `.mcworld` scoped-storage import fix.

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
- `dist/bedrock_optimizer-0.4.0-arm64-v8a-client.levipack`
- `dist/bedrock_optimizer-0.4.0-arm64-v8a-host.levipack`
- `dist/SHA256SUMS.txt`

### 3. Run Launcher JVM Unit Tests & Build Dual-Flavor APKs

```bash
git submodule update --init --recursive
(cd launcher && ./gradlew testClientDebugUnitTest testHostDebugUnitTest assembleClientDebug assembleHostDebug)
```

Optional deterministic signing is enabled automatically when `BO_KEYSTORE_PATH`, `BO_KEYSTORE_PASSWORD`, `BO_KEY_ALIAS`, and `BO_KEY_PASSWORD` are set in the environment.

## License & Attributions

Licensed under the [Apache License, Version 2.0](LICENSE). See [NOTICE](NOTICE) and [launcher/NOTICE](launcher/NOTICE) for full upstream attributions (`LiteLDev/LeviLauncher-Android v1.7.8`, `LiteLDev/preloader-android`, and `microsoft/libHttpClient`).
