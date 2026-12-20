# Bedrock Optimizer Android

A clean-room, Apache-2.0 licensed, performance-only native Android (`arm64-v8a`) C++20 mod for Minecraft: Bedrock Edition running under [LeviLauncher](https://github.com/LiteLDev/LeviLauncher-Android).

> **Honest Scope**: Bedrock Optimizer is strictly a **performance-only** engineering project intended for singleplayer worlds and private SMP servers. It includes zero gameplay modifications, zero cheats/exploits, and zero licensing or authentication bypasses.

## Current Milestone: `v0.3.0` (Milestone L2A — Host Manual `#000000` AMOLED Blackout Controls, Instant Wake & Read-Only ARM64 Engine Xref Resolver)

Milestone L2A builds on the Layer 1 graphics engine — hooking **only standard Khronos/Android Layer 1 graphics entrypoints** (`libvulkan.so`, `libEGL.so`, `libGLESv2.so`/`libGLESv3.so`) resolved dynamically at runtime via `dlopen(..., RTLD_NOLOAD | RTLD_LAZY)` + `dlsym` — with **zero direct graphics `DT_NEEDED` linkage** and **zero `libminecraftpe.so` hooks or hardcoded offsets**:

- **Host Manual `#000000` AMOLED Blackout Floating Button & Double-Tap-to-Wake (`profile: "host"`, Schema `v4`)**: Defaults to `host.trigger_mode: "manual"` so menus and worlds stay 100% visible until you tap the floating **OLED** button (or toggle inside LeviLauncher's ModMenu drawer). While blackout is active, double-tapping anywhere on screen (`host.double_tap_to_wake`, `host.double_tap_window_ms`) interrupts frame pacing in `< 1 ms` and restores normal rendering cleanly without ever consuming normal gameplay touches when blackout is off. Setting `host.trigger_mode: "delay"` retains the `host.headless_delay_seconds` countdown with early manual override.
- **Zero-Root Read-Only Single-Pass ARM64 Engine Xref Resolver (`diagnostics.dump_engine_probe`)**: Once after boot grace, maps `libminecraftpe.so` read-only via `mmap(PROT_READ, MAP_PRIVATE)` + RAII `munmap`, scans `.rodata` and `.text` in a single pass for `ADRP+ADD` / `ADR` xrefs (with register-clobber invalidation and backward AArch64 prologue discovery) plus bounded keyword discovery, and writes `data/engine_probe.json` atomically with zero hooks and zero root.
- **Dual Vulkan & OpenGL ES Backend Latch + Two-Tier Coexistence**: Automatically attaches to whichever graphics backend RenderDragon initializes (including one-time post-grace late-attach if loaded lazily). When `Sodium+` (`libbedrock_sodium.so`) or `BedrockTools` is detected, Bedrock Optimizer yields all intrusive `glDraw*` hooks and disables GL blackout clears while keeping `eglSwapBuffers` attached at `HookPriority::Lowest` for read-only FPS / 1% low telemetry and client frame pacing (leaving Vulkan hooks active).
- **Rolling Frame Telemetry (`data/telemetry_snapshot.json` + `logcat`)**: Zero-allocation 240-sample ring buffer tracking average FPS, 1% low FPS, avg/p95/p99/max frame times, active graphics backend, render thread name, `egl_swap`/`gles_draw` hook states, host trigger/blackout state, skipped draw calls, and rendered preview frames — with clean rolling-window reset on blackout enter/exit transitions.
- **Client Hybrid Frame Pacer (`client.target_fps`, `client.precise_pacing`)**: Drift-free client frame pacing (`0` uncapped or `20–120` FPS) with optional sub-millisecond spin finish and automatic stall reset (no catch-up bursts).
- **ANR-Safe Headless GPU Bypass & Zero-Strobe Preview**: Strictly excludes the Android main UI thread and HWUI `"RenderThread"`, clears to pure `#000000` black only when `host.render_every_n_frames == 0` (preventing strobing during periodic `scrcpy` previews), saves/restores GL state or checks tracked inline-subpass Vulkan color passes, and slices pacing waits `<= 20 ms` (hard-capped `<= 250 ms`).
- **2-Strike Boot-Grace Safe Mode + Non-Root Reset**: Atomically tracks early-boot strikes in `data/safe_mode_state.json`, clears strikes after 10 seconds of stable startup or on clean shutdown, auto-resets on mod upgrades, and provides a one-shot non-root recovery toggle (`safe_mode.reset_strikes_now`).
- **Portable C++20 Core & 8-Test Host CTest Suite (`core/`, `tests/`)**: Host-testable static library (`bedrock_optimizer_core`) with zero Android NDK or `preloader-android` dependencies.
- **Deterministic ARM64 `.levipack` Packaging & CI**: POSIX build pipeline targeting Android NDK `28.2.13676358`, API `28+`, `arm64-v8a`, `c++_shared`, and 16 KB page alignment (`-Wl,-z,max-page-size=16384`), pinned to LeviLauncher `v1.7.8`'s exact `preloader-android` commit (`cc08b40a`).

## Roadmap

- **Phase A (Foundation & Layer 1 Graphics)**:
  - **L0 (`v0.1.0`)**: Zero-hook ARM64 skeleton, portable C++20 core + CTest, typed config/schema v1, 2-strike boot-grace Safe Mode, read-only Vulkan/GLES & coexistence probe, POSIX `.levipack` packaging, and CI.
  - **L1 (`v0.2.0`)**: Dynamic dual Vulkan/GLES Layer 1 hook engine, zero-alloc rolling frame telemetry, client hybrid frame pacer, ANR-safe host headless GPU bypass + `#000000` blackout, `Sodium+` yield guard, and non-root Safe Mode reset.
  - **L1.1 (`v0.2.1`)**: Host startup menu delay (`host.headless_delay_seconds`, schema v3), zero-strobe preview policy (`render_every_n_frames > 0`), and two-tier `Sodium+`/`BedrockTools` coexistence keeping `eglSwapBuffers` telemetry/pacing active at `Lowest` priority.
- **Phase B (Host Controls, Engine Discovery & Measured Optimizations)**:
  - **L2A (`v0.3.0`)**: Host manual `#000000` AMOLED blackout floating button + double-tap-to-wake (schema v4), race-free instant wake pacer interrupt, clean telemetry transition resets, and zero-root read-only single-pass ARM64 `ADRP+ADD` engine xref resolver (`data/engine_probe.json`).
  - **L2B+ (`v0.3.1+`)**: Benchmark-verified engine telemetry and independently toggleable singleplayer/private-SMP optimizations built from real-device `engine_probe.json` anchor captures, guarded by Safe Mode and coexistence rules.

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
- `dist/bedrock_optimizer-0.3.0-arm64-v8a.levipack`
- `dist/SHA256SUMS.txt`

Import the `.levipack` file into LeviLauncher (`v1.7.8+`) to install.

## License

Licensed under the [Apache License, Version 2.0](LICENSE). See [NOTICE](NOTICE) for third-party attributions.
