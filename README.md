# Bedrock Optimizer Android

A clean-room, Apache-2.0 licensed, performance-only native Android (`arm64-v8a`) C++20 mod for Minecraft: Bedrock Edition running under [LeviLauncher](https://github.com/LiteLDev/LeviLauncher-Android).

> **Honest Scope**: Bedrock Optimizer is strictly a **performance-only** engineering project intended for singleplayer worlds and private SMP servers. It includes zero gameplay modifications, zero cheats/exploits, and zero licensing or authentication bypasses.

## Current Milestone: `v0.2.1` (Milestone L1.1 — Host Startup Menu Delay, Zero-Strobe Preview & Two-Tier Coexistence)

Milestone L1.1 refines the Layer 1 graphics engine — hooking **only standard Khronos/Android Layer 1 graphics entrypoints** (`libvulkan.so`, `libEGL.so`, `libGLESv2.so`/`libGLESv3.so`) resolved dynamically at runtime via `dlopen(..., RTLD_NOLOAD | RTLD_LAZY)` + `dlsym` — with **zero direct graphics `DT_NEEDED` linkage** and **zero `libminecraftpe.so` hooks or hardcoded offsets**:

- **Dual Vulkan & OpenGL ES Backend Latch + Two-Tier Coexistence**: Automatically attaches to whichever graphics backend RenderDragon initializes (including one-time post-grace late-attach if loaded lazily). When `Sodium+` (`libbedrock_sodium.so`) or `BedrockTools` is detected, Bedrock Optimizer yields all intrusive `glDraw*` hooks and disables GL blackout clears while keeping `eglSwapBuffers` attached at `HookPriority::Lowest` for read-only FPS / 1% low telemetry and client frame pacing (leaving Vulkan hooks active).
- **Rolling Frame Telemetry (`data/telemetry_snapshot.json` + `logcat`)**: Zero-allocation 240-sample ring buffer tracking average FPS, 1% low FPS, avg/p95/p99/max frame times, active graphics backend, render thread name, `egl_swap`/`gles_draw` hook states, headless delay countdown, skipped draw calls, and rendered preview frames.
- **Client Hybrid Frame Pacer (`client.target_fps`, `client.precise_pacing`)**: Drift-free client frame pacing (`0` uncapped or `20–120` FPS) with optional sub-millisecond spin finish and automatic stall reset (no catch-up bursts).
- **ANR-Safe Host Headless GPU Bypass, Startup Menu Delay & Zero-Strobe Preview (`profile: "host"`)**: Keeps menus and world loading responsive during `host.headless_delay_seconds` (default `30`s, clamped `0–300`s) before engaging draw bypass on the game render thread only (strictly excluding the Android main UI thread and HWUI `"RenderThread"`). Clears to pure `#000000` black only when `host.render_every_n_frames == 0` (preventing black strobing during periodic `scrcpy` previews), with full GL state save/restore or tracked inline-subpass Vulkan color-pass clears, and paces presents at `4–30` FPS with interruptible `<= 20 ms` wait slices (hard-capped `<= 250 ms`).
- **2-Strike Boot-Grace Safe Mode + Non-Root Reset**: Atomically tracks early-boot strikes in `data/safe_mode_state.json`, clears strikes after 10 seconds of stable startup (preventing Android Recents `SIGKILL` false trips) or on clean shutdown, auto-resets on mod upgrades, and provides a one-shot non-root recovery toggle (`safe_mode.reset_strikes_now`).
- **Portable C++20 Core & 6-Test Host CTest Suite (`core/`, `tests/`)**: Host-testable static library (`bedrock_optimizer_core`) with zero Android NDK or `preloader-android` dependencies.
- **Deterministic ARM64 `.levipack` Packaging & CI**: POSIX build pipeline targeting Android NDK `28.2.13676358`, API `28+`, `arm64-v8a`, `c++_shared`, and 16 KB page alignment (`-Wl,-z,max-page-size=16384`).

## Roadmap

- **Phase A (Foundation & Layer 1 Graphics)**:
  - **L0 (`v0.1.0`)**: Zero-hook ARM64 skeleton, portable C++20 core + CTest, typed config/schema v1, 2-strike boot-grace Safe Mode, read-only Vulkan/GLES & coexistence probe, POSIX `.levipack` packaging, and CI.
  - **L1 (`v0.2.0`)**: Dynamic dual Vulkan/GLES Layer 1 hook engine, zero-alloc rolling frame telemetry, client hybrid frame pacer, ANR-safe host headless GPU bypass + `#000000` blackout, `Sodium+` yield guard, and non-root Safe Mode reset.
  - **L1.1 (`v0.2.1`)**: Host startup menu delay (`host.headless_delay_seconds`, schema v3), zero-strobe preview policy (`render_every_n_frames > 0`), and two-tier `Sodium+`/`BedrockTools` coexistence keeping `eglSwapBuffers` telemetry/pacing active at `Lowest` priority.
- **Phase B (Engine Telemetry & Measured Optimizations)**:
  - **L2+ (`v0.3.0+`)**: Version-safe engine diagnostics and independently toggleable, benchmark-verified CPU/memory/render optimizations for singleplayer and private SMP sessions, each guarded by Safe Mode and companion-mod yield rules.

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
- `dist/bedrock_optimizer-0.2.1-arm64-v8a.levipack`
- `dist/SHA256SUMS.txt`

Import the `.levipack` file into LeviLauncher (`v1.7.8+`) to install.

## License

Licensed under the [Apache License, Version 2.0](LICENSE). See [NOTICE](NOTICE) for third-party attributions.
