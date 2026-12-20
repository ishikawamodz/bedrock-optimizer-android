# PROGRESS.md — Bedrock Optimizer Android

## Current Status: Milestone L0 (`v0.1.0` Foundation) — Complete

### Verified Upstream Pin
- **`LiteLDev/preloader-android`**: Tag `0.2.3`, commit `92a5b2d49724ff76e66378b7b753373054fd7301`
- **Source Tarball SHA256**: `1794d67defd98c583e09ea738af1476082a3a4d76cc9e85c5eab3843e3a88f7f`
- **`LiteLDev/LeviLauncher-Android` `v1.7.8`**: Submodule `app/src/main/cpp/preloader` verified at `cc08b40a31471d3e2dedb267f5f17b28da2b0604`
- **Android NDK**: `28.2.13676358`, ABI `arm64-v8a`, Platform `android-28`, STL `c++_shared`

### Milestone L0 Deliverables
- [x] Portable C++20 static core library (`bedrock_optimizer_core`) with zero Android NDK / preloader dependencies:
  - `Version.hpp` single source of truth (`bedrock_optimizer`, `0.1.0`, config schema v1)
  - `Config.{hpp,cpp}` typed `OptimizerConfig` aggregate, validation/clamping, JSON serialization, and JSON Schema generator
  - `SafeMode.{hpp,cpp}` deterministic 2-strike boot-grace state machine with atomic sibling-rename persistence
  - `MapsProbe.{hpp,cpp}` read-only `/proc/self/maps` parser, Vulkan/GLES backend inference, Sodium+/BedrockTools coexistence plan, and atomic `probe_report.json` writer
- [x] Native Android mod entry (`src/`) registered with `PL_REGISTER_MOD`, using `pl::config::ConfigFile<bo::OptimizerConfig>`, exception-safe lifecycle methods, and joinable `std::condition_variable`-cancellable boot-grace worker
- [x] Host `config_generator` CLI emitting canonical `config.json` and `config.schema.json`
- [x] Host CTest unit suite (`test_config`, `test_safe_mode`, `test_maps_probe`) compiled with `-Wall -Wextra -Wpedantic -Werror`
- [x] POSIX packaging pipeline (`scripts/package.sh`) producing `dist/bedrock_optimizer-0.1.0-arm64-v8a.levipack` and `dist/SHA256SUMS.txt` with automated `AArch64` ELF and zero-hook symbol checks
- [x] GitHub Actions CI (`.github/workflows/ci.yml`) covering host tests and Android `arm64-v8a` packaging
- [x] Zero runtime hooks in L0 (strictly read-only diagnostics foundation)

### CI & Upstream ABI Parity Verification
- **PR #1 CI Root Cause (`run 50639553971`)**: `android-actions/setup-android@v3` executed `sdkmanager tools`, which failed with `Warning: Failed to find package 'tools'` (exit code `1`) because Google removed the deprecated `tools` SDK package. Additionally, piping `yes | sdkmanager ...` under GitHub Actions' default `bash -eo pipefail` risks `SIGPIPE` (`141`), and `ubuntu-latest` pre-sets `ANDROID_NDK_HOME` to a different NDK version.
- **CI Fix (`.github/workflows/ci.yml`)**: Removed `android-actions/setup-android@v3`, located the runner's preinstalled `sdkmanager` under `${ANDROID_HOME}/cmdline-tools`, installed `platforms;android-28` and `ndk;28.2.13676358` with `SIGPIPE`-safe `{ yes || true; } | "${SDKMANAGER}" ...` (preserving real `sdkmanager` exit codes), and explicitly exported `ANDROID_HOME`, `ANDROID_SDK_ROOT`, and `ANDROID_NDK_HOME=${SDK_ROOT}/ndk/28.2.13676358` to `${GITHUB_ENV}`.
- **`preloader-android` ABI Parity Audit (`0.2.3` `92a5b2d4` vs `LeviLauncher-Android v1.7.8` submodule `cc08b40a`)**: Verified that `92a5b2d4` (`0.2.3`) is the direct ancestor (`merge-base`) of `cc08b40a` (15 commits ahead). Only 4 headers under `include/pl/` changed (`Input.hpp`, `ModMenu.hpp`, new `ModMenuConfig.hpp`, new `Platform.hpp`), all strictly additive UI/platform helpers unused by `bedrock_optimizer`. Zero changes to `PLGetModRegistration`, `ll::mod::NativeMod`, `pl::log::Logger`, or `pl::config`. **Result**: 100% ABI parity confirmed; `0.2.3` pin retained.

### Upcoming Roadmap
- **Phase A (M1–M2)**: Device telemetry validation across Vulkan (e.g. Dimensity 9500s) and OpenGL ES (e.g. Helio G99) devices, frame-time / GC / allocation telemetry, and coexistence-aware hook scaffolding.
- **Phase B (M3+)**: Measured, toggleable, version-safe performance optimizations for singleplayer and private SMP worlds, guarded by Safe Mode and automated regression benchmarks.
