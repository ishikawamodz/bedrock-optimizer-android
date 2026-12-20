# Changelog

All notable changes to Bedrock Optimizer Android are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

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
