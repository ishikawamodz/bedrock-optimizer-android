# GEMINI.md — Bedrock Optimizer Android Engineering Memory

## Project Identity & Scope

- **Repository**: `ishikawamodz/bedrock-optimizer-android`
- **Mod ID / Library**: `bedrock_optimizer` (`libbedrock_optimizer.so`)
- **Display Name**: `Bedrock Optimizer`
- **Current Version**: `0.2.1` (Milestone L1.1 — Host Startup Menu Delay, Zero-Strobe Preview Policy & Two-Tier `Sodium+`/`BedrockTools` Coexistence; Config Schema `v3`)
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
  - Pins `app/src/main/cpp/preloader` submodule at `cc08b40a31471d3e2dedb267f5f17b28da2b0604` (100% ABI parity verified with `0.2.3`).
  - Expects `manifest.json` with `"type": "preload-native"`, `"entry": "libbedrock_optimizer.so"`, `"minecraft_versions": ["1.21.*", "1.26.*"]`, and `.levipack` archive layout `bedrock_optimizer/{libbedrock_optimizer.so, manifest.json, config/config.json, config/config.schema.json}`.
- **Verified Public `include/pl/` API Surface**:
  - `PL_REGISTER_MOD(TYPE, INSTANCE_EXPR)` (`<pl/Mod.hpp>`) -> exports `PLGetModRegistration`.
  - `ll::mod::NativeMod::current()` -> `getLogger()`, `getId()`, `getName()`, `getModDir()`, `getDataDir()`, `getConfigDir()`, `getResourceDir()`.
  - `pl::config::ConfigFile<T>` (`<pl/Config.hpp>`) -> requires `pl::config::TypedConfig<T>` (reflectable C++20 aggregate via `Boost.PFR` + integral `version` member) and `pl::config::Schema<T>` metadata specializations.
  - `pl::memory::hook(FuncPtr target, FuncPtr detour, FuncPtr* originalFunc, HookPriority priority)` (returns `0` on success), `pl::memory::unhook(FuncPtr target, FuncPtr detour)`, and RAII `pl::memory::HookHandle` (`<pl/memory/Hook.hpp>`).
  - Android STL: `c++_shared`, page alignment `-Wl,-z,max-page-size=16384`, visibility `-fvisibility=hidden -fvisibility-inlines-hidden`, post-build `CMAKE_STRIP --strip-unneeded`.

## Architecture

```text
core/                                # Portable C++20 static library (bedrock_optimizer_core)
├── include/bo/Version.hpp           # Single source of truth: mod ID, version (0.2.1), schema v3
├── include/bo/Config.hpp            # Typed OptimizerConfig v3 aggregate, validation, JSON & schema
├── include/bo/SafeMode.hpp          # 2-strike boot-grace state machine + non-root manual reset
├── include/bo/MapsProbe.hpp         # Read-only /proc/self/maps parser, Vulkan/GLES & mod probe
├── include/bo/FrameTelemetry.hpp    # Zero-alloc 240-sample rolling FPS/1%low/p95/p99 ring buffer
├── include/bo/FramePacer.hpp        # Drift-free frame pacer (<= 250 ms cap, stall reset, spin finish)
├── include/bo/HeadlessPolicy.hpp    # Main/HWUI filter + startup menu delay & zero-strobe preview policy
└── src/*.cpp                        # Zero Android NDK / zero preloader-android dependencies
src/
├── main.cpp                         # PL_REGISTER_MOD registration
├── config_generator.cpp             # Host CLI emitting canonical config.json & config.schema.json
├── hooks/
│   └── GraphicsHooks.*              # Dynamic dlopen(RTLD_NOLOAD)+dlsym Vulkan/EGL/GLES L1 hooks
└── mod/
    ├── ConfigSchema.hpp             # pl::config::Schema<T> specializations for v3 OptimizerConfig
    ├── BedrockOptimizerMod.*        # Exception-safe lifecycle + unified joinable CV worker
tests/                               # Host CTest unit suite (6 tests, -Wall -Wextra -Wpedantic -Werror)
scripts/package.sh                   # POSIX bash build, ELF/16KB/DT_NEEDED audit, .levipack & SHA256SUMS
.github/workflows/ci.yml             # Host CTest + Android arm64-v8a packaging CI
```

## Non-Negotiable Guardrails

1. **Apache-2.0 Clean-Room Only**: Never copy or inspect `LiteLDev/LeviOptimize` (GPL-3.0) or any GPL/AGPL code. Zero JS add-on monorepo bleed.
2. **Public SDK Headers Only**: Include only public `<pl/...>` headers from `preloader-android/include`. Never include private `preloader-android/src/` headers or removed legacy mod-menu bridges.
3. **Pinned Toolchain & ABI**: Android NDK `28.2.13676358`, CMake `3.22+`, Ninja, Android API `28+`, `arm64-v8a` ONLY, `ANDROID_STL=c++_shared`, C++20.
4. **Layer 1 Graphics Discipline & Zero Direct Graphics Linkage**: Never link `libEGL.so`, `libGLESv2.so`, `libGLESv3.so`, `libvulkan.so`, or `libminecraftpe.so` (`DT_NEEDED`); resolve all graphics symbols dynamically via `dlopen(..., RTLD_NOLOAD | RTLD_LAZY)` + `dlsym`. Zero `libminecraftpe.so` hooks/offsets in L1. Never hook `glViewport`.
5. **Dual Vulkan/GLES & Two-Tier Companion Mod Coexistence**: Never assume GLES-only (RenderDragon runs Vulkan or OpenGL ES depending on device/driver). When `coexistence.yield_gles_hooks == true` (`Sodium+` / `libbedrock_sodium.so` or `BedrockTools` detected), yield ALL `glDraw*` hooks and disable GL blackout state mutation, while keeping `eglSwapBuffers` attached at `pl::memory::HookPriority::Lowest` for read-only FPS / 1% low telemetry and client frame pacing, and permitting Vulkan hooks to attach cleanly.
6. **ANR-Safe Headless, Menu Delay & Zero-Strobe Rule**: Never block, sleep, or skip draws on the Android main UI thread (`tid == pid`) or HWUI (`"RenderThread"`). Never bypass draws or clear black during the startup menu window (`elapsed_seconds < host.headless_delay_seconds`, default 30s). Never perform `#000000` blackout clears when `host.render_every_n_frames > 0` (pure `#000000` blackout runs only when `render_every_n_frames == 0`). Never call `std::thread::detach()`. Slice pacing waits `<= 20 ms` via CV wait checking stop flag, cap single-frame waits `<= 250 ms`, and join the unified worker idempotently on `disable()` and `unload()`.
7. **Safe GL & Vulkan Blackout State Discipline**: GLES blackout verifies current context/draw surface, enforces `!mGlesHooksYielded`, and saves/restores `GL_DRAW_FRAMEBUFFER_BINDING`, `GL_COLOR_CLEAR_VALUE`, `GL_COLOR_WRITEMASK`, and `GL_SCISSOR_TEST`. Vulkan blackout tracks `VkRenderPass -> hasColorAttachment` and requires `VK_SUBPASS_CONTENTS_INLINE`, never clearing depth-only, secondary-command-buffer, or untracked render passes.
8. **2-Strike Boot-Grace Safe Mode & Non-Root Reset**: Increment boot strikes atomically on `load()`, reset to `0` after `boot_grace_seconds` (default 10s) or clean shutdown, auto-reset on `mod_version` upgrade, and support one-shot non-root reset via `safe_mode.reset_strikes_now`.
9. **ABI Boundary Exception Safety**: `load()`, `enable()`, `disable()`, `unload()`, and every graphics hook detour must catch all exceptions internally and never unwind into `preloader-android` or graphics drivers.
10. **No Placebo Toggles**: Only ship config options backed by active runtime behavior.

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
