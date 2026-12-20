# GEMINI.md — Bedrock Optimizer Android Engineering Memory

## Project Identity & Scope

- **Repository**: `ishikawamodz/bedrock-optimizer-android`
- **Mod ID / Library**: `bedrock_optimizer` (`libbedrock_optimizer.so`)
- **Display Name**: `Bedrock Optimizer`
- **License**: Apache-2.0 (100% clean-room; see `LICENSE` and `NOTICE`)
- **Scope**: Performance-only native Android C++20 mod for Minecraft: Bedrock Edition launched via **LeviLauncher** (`preload-native`). Zero cheats, zero gameplay exploits, zero licensing/MSAL bypasses. Honest singleplayer and private-SMP performance scope.

## Verified Upstream SDK Pin

Audited against upstream repositories before code generation:

- **`LiteLDev/preloader-android`**:
  - Pinned tag: `0.2.3`
  - Commit SHA: `92a5b2d49724ff76e66378b7b753373054fd7301`
  - Source archive (`https://github.com/LiteLDev/preloader-android/archive/refs/tags/0.2.3.tar.gz`) SHA256:
    `1794d67defd98c583e09ea738af1476082a3a4d76cc9e85c5eab3843e3a88f7f`
  - Consumed via CMake `FetchContent` (`SOURCE_SUBDIR cmake/preloader-sdk` to defer `add_subdirectory` to Android builds only, matching `levilauncher-android-mod-template`).
- **`LiteLDev/LeviLauncher-Android` `v1.7.8`** (`50d3eb447d63e9665eb04de89e894fd39049664f`):
  - Pins `app/src/main/cpp/preloader` submodule at `cc08b40a31471d3e2dedb267f5f17b28da2b0604`.
  - Expects `manifest.json` with `"type": "preload-native"`, `"entry": "libbedrock_optimizer.so"`, `"minecraft_versions": ["1.21.*", "1.26.*"]`, and `.levipack` archive layout `bedrock_optimizer/{libbedrock_optimizer.so, manifest.json, config/config.json, config/config.schema.json}`.
- **Verified Public `include/pl/` API Surface**:
  - `PL_REGISTER_MOD(TYPE, INSTANCE_EXPR)` (`<pl/Mod.hpp>`) -> exports `PLGetModRegistration`.
  - `ll::mod::NativeMod::current()` -> `getLogger()`, `getId()`, `getName()`, `getModDir()`, `getDataDir()`, `getConfigDir()`, `getResourceDir()`.
  - `pl::config::ConfigFile<T>` (`<pl/Config.hpp>`) -> requires `pl::config::TypedConfig<T>` (reflectable C++20 aggregate via `Boost.PFR` + integral `version` member) and `pl::config::Schema<T>` metadata specializations.
  - Android STL: `c++_shared`, page alignment `-Wl,-z,max-page-size=16384`, visibility `-fvisibility=hidden -fvisibility-inlines-hidden`, post-build `CMAKE_STRIP --strip-unneeded`.

## Architecture

```text
core/                          # Portable C++20 static library (bedrock_optimizer_core)
├── include/bo/Version.hpp     # Single source of truth: mod ID, version, schema version
├── include/bo/Config.hpp      # Typed OptimizerConfig aggregate, validation, JSON & schema
├── include/bo/SafeMode.hpp    # 2-strike boot-grace state machine + atomic file persistence
├── include/bo/MapsProbe.hpp   # Read-only /proc/self/maps parser, Vulkan/GLES & mod probe
└── src/*.cpp                  # Zero Android NDK / zero preloader-android dependencies
src/
├── main.cpp                   # PL_REGISTER_MOD registration
├── config_generator.cpp       # Host CLI emitting canonical config.json & config.schema.json
└── mod/
    ├── ConfigSchema.hpp       # pl::config::Schema<T> specializations for OptimizerConfig
    ├── BedrockOptimizerMod.*  # Exception-safe lifecycle + joinable CV-cancellable worker
tests/                         # Host CTest unit suite (-Wall -Wextra -Wpedantic -Werror)
scripts/package.sh             # POSIX bash build, ELF/zero-hook audit, .levipack & SHA256SUMS
.github/workflows/ci.yml       # Host CTest + Android arm64-v8a packaging CI
```

## Non-Negotiable Guardrails

1. **Apache-2.0 Clean-Room Only**: Never copy or inspect `LiteLDev/LeviOptimize` (GPL-3.0) or any GPL/AGPL code. Zero JS add-on monorepo bleed.
2. **Public SDK Headers Only**: Include only public `<pl/...>` headers from `preloader-android/include`. Never include private `preloader-android/src/` headers or removed legacy mod-menu bridges.
3. **Pinned Toolchain & ABI**: Android NDK `28.2.13676358`, CMake `3.22+`, Ninja, Android API `28+`, `arm64-v8a` ONLY, `ANDROID_STL=c++_shared`, C++20.
4. **Dual Vulkan/GLES & Companion Mod Coexistence**: Never assume GLES-only (RenderDragon runs Vulkan on modern devices such as Dimensity 9500s and GLES on devices such as Helio G99). Respect `coexistence.yield_to_sodium_plus` and `coexistence.yield_to_bedrock_tools` when planning future graphics hooks.
5. **ANR-Safe Headless Rule**: Never block the Android UI/main thread; never call `std::thread::detach()`. All worker threads must be joinable and `std::condition_variable`-cancellable, joined idempotently on `disable()` and `unload()`.
6. **Zero Hardcoded Offsets**: Never hardcode `libminecraftpe.so` offsets. Any future native hooks (post-L0) must be version-safe, gated by explicit diagnostics, and guarded by Safe Mode.
7. **2-Strike Boot-Grace Safe Mode**: Increment boot strikes atomically on `load()`, reset to `0` after `boot_grace_seconds` (default 10s) of stable uptime or clean shutdown so Android Recents `SIGKILL` never falsely trips Safe Mode, and auto-reset on `mod_version` upgrade.
8. **ABI Boundary Exception Safety**: `load()`, `enable()`, `disable()`, and `unload()` must catch all exceptions internally and never allow C++ exceptions to unwind into `preloader-android`.
9. **No Placebo Toggles**: Only ship config options backed by active behavior or explicit planning logic.

## Build & Verification Commands

### Host C++20 Build, CTest & Config Generator
```bash
cmake -S . -B build-host -G Ninja -DBO_BUILD_HOST_TESTS=ON -DBO_BUILD_ANDROID_MOD=OFF
cmake --build build-host
ctest --test-dir build-host --output-on-failure
./build-host/config_generator build-host/cfg-check
```

### Android ARM64 Build & `.levipack` Packaging
```bash
bash -n scripts/package.sh
./scripts/package.sh
unzip -l dist/*.levipack
(cd dist && sha256sum -c SHA256SUMS.txt)
```
