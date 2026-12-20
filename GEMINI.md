# GEMINI.md — Bedrock Optimizer Android Engineering Memory

## Project Identity & Scope

- **Repository**: `ishikawamodz/bedrock-optimizer-android`
- **Mod ID / Library**: `bedrock_optimizer` (`libbedrock_optimizer.so`)
- **Display Name**: `Bedrock Optimizer`
- **Current Version**: `0.3.0` (Milestone L2A — Host Manual `#000000` AMOLED Blackout Floating Button, Double-Tap-to-Wake, Instant Wake Pacer Interrupt, Clean Telemetry Transition Reset & Zero-Root Read-Only Single-Pass ARM64 `ADRP+ADD` Engine Xref Resolver; Config Schema `v4`)
- **License**: Apache-2.0 (100% clean-room; see `LICENSE` and `NOTICE`)
- **Scope**: Performance-only native Android C++20 mod for Minecraft: Bedrock Edition launched via **LeviLauncher** (`preload-native`). Zero cheats, zero gameplay exploits, zero licensing/MSAL bypasses. Honest singleplayer and private-SMP performance scope.

## Verified Upstream SDK Pin & `0.2.3` vs `cc08b40a` ABI Audit

Audited directly against upstream repositories before L2A code generation:

- **`LiteLDev/LeviLauncher-Android` `v1.7.8`** (`50d3eb447d63e9665eb04de89e894fd39049664f`):
  - Pins `app/src/main/cpp/preloader` submodule at `cc08b40a31471d3e2dedb267f5f17b28da2b0604`.
  - Expects `manifest.json` with `"type": "preload-native"`, `"entry": "libbedrock_optimizer.so"`, `"minecraft_versions": ["1.21.*", "1.26.*"]`, and `.levipack` archive layout `bedrock_optimizer/{libbedrock_optimizer.so, manifest.json, config/config.json, config/config.schema.json}`.
  - `ExternalModBridge.getExternalButton()` and `InbuiltOverlayManager.showExternalButtonsForModule()` require an enabled parent `ModuleInfo` (`defaultEnabled = true`) matching `button.moduleId` and `button.defaultVisible = true` for floating buttons to display.
- **Exact ABI Diff (`0.2.3` `92a5b2d4` vs `v1.7.8` `cc08b40a`)**:
  - `include/pl/Input.hpp`: Strictly additive (`DocumentResult`, `DocumentCallback`, `openDocument`, `PLRequestDocument`); `TouchEvent`, `TouchCallback`, and `registerTouchCallback` are 100% ABI-identical.
  - `include/pl/ModMenu.hpp`: **ABI-breaking change in `struct pl::modmenu::ModuleInfo`** — `cc08b40a` appends `std::function<void(std::string_view moduleId, std::string_view key, bool isDown)> onKeybind;` to `ModuleInfo`, and `RegisterCppModule(const ModuleInfo&)` in `libpreloader.so` unconditionally reads `info.onKeybind` (`entry.on_keybind = info.onKeybind;`). Compiling against `0.2.3`'s smaller `ModuleInfo` and calling `pl::modmenu::registerModule` against `LeviLauncher v1.7.8`'s `libpreloader.so` would read uninitialized stack memory out-of-bounds. (`ButtonInfo` itself was unchanged.)
- **`LiteLDev/preloader-android` Pinned Commit**:
  - Updated CMake `FetchContent` pin from `0.2.3` to exact `LeviLauncher-Android v1.7.8` submodule commit `cc08b40a31471d3e2dedb267f5f17b28da2b0604`.
  - Source archive (`https://github.com/LiteLDev/preloader-android/archive/cc08b40a31471d3e2dedb267f5f17b28da2b0604.tar.gz`) SHA256:
    `7cde0b815f91e1d428f8164f1bd5ea802dc96a07f1e0705140539eaf4838cb7a`
  - Consumed via CMake `FetchContent` (`SOURCE_SUBDIR cmake/preloader-sdk` to defer `add_subdirectory` to Android builds only).
- **Verified Public `include/pl/` API Surface**:
  - `PL_REGISTER_MOD(TYPE, INSTANCE_EXPR)` (`<pl/Mod.hpp>`) -> exports `PLGetModRegistration`.
  - `ll::mod::NativeMod::current()` -> `getLogger()`, `getId()`, `getName()`, `getModDir()`, `getDataDir()`, `getConfigDir()`, `getResourceDir()`.
  - `pl::config::ConfigFile<T>` (`<pl/Config.hpp>`) -> requires `pl::config::TypedConfig<T>` (reflectable C++20 aggregate via `Boost.PFR` + integral `version` member) and `pl::config::Schema<T>` metadata specializations.
  - `pl::memory::hook(...)`, `pl::memory::unhook(...)`, and RAII `pl::memory::HookHandle` (`<pl/memory/Hook.hpp>`).
  - `pl::modmenu::ModuleBuilder`, `pl::modmenu::ButtonBuilder`, `unregisterButton`, `unregisterModule` (`<pl/ModMenu.hpp>`).
  - `pl::input::registerTouchCallback`, `pl::input::TouchEvent` (`<pl/Input.hpp>`).
  - Android STL: `c++_shared`, page alignment `-Wl,-z,max-page-size=16384`, visibility `-fvisibility=hidden -fvisibility-inlines-hidden`, post-build `CMAKE_STRIP --strip-unneeded`.

## Architecture

```text
core/                                # Portable C++20 static library (bedrock_optimizer_core)
├── include/bo/Version.hpp           # Single source of truth: mod ID, version (0.3.0), schema v4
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
├── config_generator.cpp             # Host CLI emitting canonical config.json & config.schema.json
├── hooks/
│   └── GraphicsHooks.*              # Dynamic dlopen(RTLD_NOLOAD)+dlsym Vulkan/EGL/GLES L1 hooks + wakeEpoch
├── host/
│   └── HostControls.*               # Floating AMOLED Blackout button + mInputActive-gated double-tap wake
├── engine/
│   └── EngineProbeRunner.*          # Zero-root read-only PROT_READ mmap + RAII munmap -> data/engine_probe.json
└── mod/
    ├── ConfigSchema.hpp             # pl::config::Schema<T> specializations for v4 OptimizerConfig
    ├── BedrockOptimizerMod.*        # Exception-safe lifecycle + unified joinable CV worker
tests/                               # Host CTest unit suite (8 tests, -Wall -Wextra -Wpedantic -Werror)
scripts/package.sh                   # POSIX bash build, ELF/16KB/DT_NEEDED audit, .levipack & SHA256SUMS
.github/workflows/ci.yml             # Host CTest + Android arm64-v8a packaging CI
```

## Non-Negotiable Guardrails

1. **Apache-2.0 Clean-Room Only**: Never copy or inspect `LiteLDev/LeviOptimize` (GPL-3.0) or any GPL/AGPL code. Zero JS add-on monorepo bleed.
2. **Public SDK Headers Only**: Include only public `<pl/...>` headers from `preloader-android/include`. Never include private `preloader-android/src/` headers or removed legacy mod-menu bridges.
3. **Pinned Toolchain & ABI**: Android NDK `28.2.13676358`, CMake `3.22+`, Ninja, Android API `28+`, `arm64-v8a` ONLY, `ANDROID_STL=c++_shared`, C++20.
4. **Layer 1 Graphics Discipline & Zero `libminecraftpe.so` Hooks in L2A**: Never link `libEGL.so`, `libGLESv2.so`, `libGLESv3.so`, `libvulkan.so`, or `libminecraftpe.so` (`DT_NEEDED`); resolve all graphics symbols dynamically via `dlopen(..., RTLD_NOLOAD | RTLD_LAZY)` + `dlsym`. Zero `libminecraftpe.so` hooks, patches, or hardcoded offsets in L2A (`EngineProbeRunner` is strictly read-only `PROT_READ` `mmap`). Never hook `glViewport`.
5. **Dual Vulkan/GLES & Two-Tier Companion Mod Coexistence**: Never assume GLES-only. When `coexistence.yield_gles_hooks == true` (`Sodium+` / `libbedrock_sodium.so` or `BedrockTools` detected), yield ALL `glDraw*` hooks and disable GL blackout state mutation, while keeping `eglSwapBuffers` attached at `pl::memory::HookPriority::Lowest` for read-only FPS / 1% low telemetry and client frame pacing, and permitting Vulkan hooks to attach cleanly.
6. **Input, Floating Button & Race-Free Instant Wake Safety**: Gate all `pl::input` callbacks behind `std::atomic<bool> mInputActive{false}` (flipped `false` immediately in `shutdown()` before unregistering UI). Never consume normal Minecraft touches when blackout is inactive. Double-tap-to-wake acts only while Host blackout is active and immediately interrupts `mPacerCv` via a pre-captured `mWakeEpoch` so the render thread breaks out of host sleep in `< 1 ms`.
7. **ANR-Safe Headless, Manual/Delay Trigger & Zero-Strobe Rule**: Never block, sleep, or skip draws on the Android main UI thread (`tid == pid`) or HWUI (`"RenderThread"`). Default `host.trigger_mode = "manual"` keeps menus/world 100% visible until manually engaged; `"delay"` honors `headless_delay_seconds` (default 30s) with early manual override. Never perform `#000000` blackout clears when `host.render_every_n_frames > 0`. Never call `std::thread::detach()`. Slice pacing waits `<= 20 ms` via CV wait, cap single-frame waits `<= 250 ms`, and join the unified worker idempotently on `disable()` and `unload()`.
8. **Safe GL & Vulkan Blackout State Discipline**: GLES blackout verifies current context/draw surface, enforces `!mGlesHooksYielded`, and saves/restores `GL_DRAW_FRAMEBUFFER_BINDING`, `GL_COLOR_CLEAR_VALUE`, `GL_COLOR_WRITEMASK`, and `GL_SCISSOR_TEST`. Vulkan blackout tracks `VkRenderPass -> hasColorAttachment` and requires `VK_SUBPASS_CONTENTS_INLINE`.
9. **2-Strike Boot-Grace Safe Mode & Non-Root Reset**: Increment boot strikes atomically on `load()`, reset to `0` after `boot_grace_seconds` (default 10s) or clean shutdown, auto-reset on `mod_version` upgrade, and support one-shot non-root reset via `safe_mode.reset_strikes_now`.
10. **ABI Boundary Exception Safety & No Placebo Toggles**: `load()`, `enable()`, `disable()`, `unload()`, and every graphics/input/ModMenu callback must catch all exceptions internally and never unwind across DSO boundaries. Only ship config options backed by active runtime behavior.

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
