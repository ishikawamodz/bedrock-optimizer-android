# Bedrock Optimizer Android

A clean-room, Apache-2.0 licensed, performance-only native Android (`arm64-v8a`) C++20 mod for Minecraft: Bedrock Edition running under [LeviLauncher](https://github.com/LiteLDev/LeviLauncher-Android).

> **Honest Scope**: Bedrock Optimizer is strictly a **performance-only** engineering project intended for singleplayer worlds and private SMP servers. It includes zero gameplay modifications, zero cheats/exploits, and zero licensing or authentication bypasses.

## Current Milestone: `v0.1.0` (Milestone L0 — Foundation)

Milestone L0 intentionally installs **zero runtime hooks** into `libminecraftpe.so`, OpenGL ES, EGL, or Vulkan. It establishes and verifies the clean-room native toolchain, safety architecture, and read-only diagnostics pipeline before any runtime optimization hooks are introduced:

- **Portable C++20 Core (`core/`)**: Host-testable static library (`bedrock_optimizer_core`) with zero Android NDK or `preloader-android` dependencies.
- **Typed Config & Schema Generator**: `config.json` + `config.schema.json` compatible with LeviLauncher's mod config editor and `pl::config::ConfigFile`.
- **2-Strike Boot-Grace Safe Mode**: Atomically tracks early-boot strikes in `data/safe_mode_state.json`, automatically clears strikes after 10 seconds of stable startup (so Android Recents `SIGKILL` never falsely trips Safe Mode) or on clean shutdown, and resets automatically on mod version upgrades.
- **Read-Only `/proc/self/maps` Probe**: Detects active graphics libraries (Vulkan vs. OpenGL ES vs. dual) and co-loaded companion mods (`Sodium+`, `BedrockTools`, `LeviOptimize`), planning safe hook-yield coexistence and writing `data/probe_report.json` after boot grace.
- **Deterministic ARM64 `.levipack` Packaging & CI**: POSIX build pipeline targeting Android NDK `28.2.13676358`, API `28+`, `arm64-v8a`, `c++_shared`, and 16 KB page alignment (`-Wl,-z,max-page-size=16384`).

## Roadmap

- **Phase A (Foundation & Diagnostics)**:
  - **L0 (`v0.1.0`)**: Zero-hook ARM64 skeleton, portable C++20 core + CTest, typed config/schema, 2-strike boot-grace Safe Mode, read-only Vulkan/GLES & coexistence probe, POSIX `.levipack` packaging, and CI.
  - **L1–L2**: Device probe collection across Vulkan and OpenGL ES Android SoCs, low-overhead frame/tick telemetry, and coexistence-aware hook framework.
- **Phase B (Measured Optimizations)**:
  - **L3+**: Independently toggleable, benchmark-verified CPU/memory/render optimizations for singleplayer and private SMP sessions, each guarded by Safe Mode and companion-mod yield rules.

## Requirements

- **Host Tests**: CMake `3.22+`, Ninja, C++20 compiler (`g++` or `clang++`), Python 3 (optional JSON check)
- **Android Build**: Android SDK with **NDK `28.2.13676358`**, `platforms;android-28`, `unzip`, `sha256sum`

## Building & Testing

### 1. Run Host C++20 Unit Tests & Config Generator

```bash
cmake -S . -B build-host -G Ninja \
  -DBO_BUILD_HOST_TESTS=ON \
  -DBO_BUILD_ANDROID_MOD=OFF
cmake --build build-host
ctest --test-dir build-host --output-on-failure
./build-host/config_generator build-host/cfg-check
```

### 2. Build Android `arm64-v8a` `.levipack`

Ensure `ANDROID_HOME` (with `ndk/28.2.13676358`) or `ANDROID_NDK_HOME` is set, then run:

```bash
./scripts/package.sh
```

Outputs are written to `dist/`:
- `dist/bedrock_optimizer-0.1.0-arm64-v8a.levipack`
- `dist/SHA256SUMS.txt`

Import the `.levipack` file into LeviLauncher (`v1.7.8+`) to install.

## License

Licensed under the [Apache License, Version 2.0](LICENSE). See [NOTICE](NOTICE) for third-party attributions.
