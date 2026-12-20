# PROGRESS.md — Bedrock Optimizer Android

## Current Status: Milestone L1.1 (`v0.2.1` — Host Startup Menu Delay, Zero-Strobe Preview Policy & Two-Tier Coexistence) — Complete

### Verified Upstream Pin & Hook API
- **`LiteLDev/preloader-android`**: Tag `0.2.3`, commit `92a5b2d49724ff76e66378b7b753373054fd7301`
  - Verified public hook header: `<pl/memory/Hook.hpp>`
  - Verified symbols: `pl::memory::hook(FuncPtr target, FuncPtr detour, FuncPtr* originalFunc, HookPriority priority = HookPriority::Normal)` (returns `0` on success), `pl::memory::unhook(FuncPtr target, FuncPtr detour)`, and RAII `pl::memory::HookHandle`
- **Source Tarball SHA256**: `1794d67defd98c583e09ea738af1476082a3a4d76cc9e85c5eab3843e3a88f7f`
- **`LiteLDev/LeviLauncher-Android` `v1.7.8`**: Submodule `app/src/main/cpp/preloader` verified at `cc08b40a31471d3e2dedb267f5f17b28da2b0604` (100% ABI parity confirmed)
- **Android NDK**: `28.2.13676358`, ABI `arm64-v8a`, Platform `android-28`, STL `c++_shared`, 16 KB `PT_LOAD` alignment (`0x4000`)

### Milestone L1.1 (`v0.2.1`) Deliverables
- [x] **Host Startup Menu Delay (`host.headless_delay_seconds`, Config Schema `v3`)**:
  - `Version.hpp` / `CMakeLists.txt`: Bumped to `0.2.1`, schema `v3` (smooth `v1/v2 -> v3` upgrade keeping default `30`s).
  - `HeadlessPolicy.{hpp,cpp}`: Extended `FrameAction` with `delay_active` and `delay_remaining_seconds`; keeps menus and world loading rendering normally at uncapped FPS until `elapsed_seconds >= host.headless_delay_seconds` (clamped `[0, 300]`, default `30`).
  - `GraphicsHooks.{hpp,cpp}`: Atomically captures `mFirstEligiblePresentNs` via `compare_exchange_strong` on first eligible game present (reset on `install()` and `uninstall()`), evaluates Frame 0 with `elapsed = -1` so `mBypassDrawsActive` and `mBlackoutClearActive` start `false`, and updates telemetry `headless_active` / `headless_delay_remaining_seconds`.
- [x] **Zero-Strobe Preview Policy**:
  - Pure `#000000` blackout clears now run ONLY when `host.render_every_n_frames == 0`. Whenever `render_every_n_frames > 0`, `perform_blackout_clear` is always `false`, eliminating black strobing between periodic preview frames.
- [x] **Two-Tier `Sodium+` / `BedrockTools` Coexistence**:
  - When `coexistence.yield_gles_hooks == true`, yields ALL `glDraw*` hooks and disables GL blackout state mutation (`performSafeGlesBlackout()` never runs), while keeping `eglSwapBuffers` attached at `pl::memory::HookPriority::Lowest` for read-only FPS / 1% low telemetry and client frame pacing.
  - `FrameTelemetry.{hpp,cpp}` & `BedrockOptimizerMod.cpp`: Added `egl_swap_hook_active`, `gles_draw_hooks_active`, and `headless_delay_remaining_seconds` to `TelemetrySnapshot`, summary logs, JSON snapshots, and startup/late-attach logs.
- [x] **Expanded Unit Tests (6/6 passing)**: Verified v3 defaults/clamping/upgrades, startup menu delay countdown, zero-strobe invariant, `headless_delay_seconds == 0` immediate engage, and two-tier telemetry reporting.

### Milestone L1 (`v0.2.0`) Deliverables (Completed & Merged in PR #2)
- [x] **Portable Core Extensions (`core/` -> `bedrock_optimizer_core`, zero Android/preloader deps)**:
  - `Version.hpp`: Bumped to `0.2.0`, config schema `v2`.
  - `Config.{hpp,cpp}`: Added `SafeModeConfig.reset_strikes_now`, `ClientConfig` (`target_fps`, `precise_pacing`), `HostConfig` (`headless_render_bypass`, `blackout_clear`, `max_present_fps`, `render_every_n_frames`), `TelemetryConfig` (`enabled`, `snapshot_interval_seconds`, `log_summary_interval_seconds`), `resolveEffectiveProfile()`, clamping, smooth v1 -> v2 upgrade parsing, and v2 JSON Schema generation.
  - `SafeMode.{hpp,cpp}`: Added atomic `resetStrikesManually(currentModVersion)` for non-root Safe Mode reset via config.
  - `FrameTelemetry.{hpp,cpp}`: Thread-safe, zero-allocation 240-sample rolling ring buffer computing `avg_fps`, `one_percent_low_fps`, `avg_frame_ms`, `p95_frame_ms`, `p99_frame_ms`, `max_frame_ms`, active backend, render thread name, skipped draw count, preview frame count, and atomic `data/telemetry_snapshot.json` export.
  - `FramePacer.{hpp,cpp}`: Drift-free frame pacer with stall reset (`> 2 * frame_interval`), sub-ms spin finish option, and hard `250 ms` single-frame wait safety ceiling.
  - `HeadlessPolicy.{hpp,cpp}`: Deterministic thread filter rejecting Android main UI (`tid == pid`) and HWUI (`"RenderThread"`) plus host draw-bypass, `#000000` blackout, and periodic `scrcpy` preview frame policy.
- [x] **Native Layer 1 Dynamic Graphics Hook Engine (`src/hooks/GraphicsHooks.{hpp,cpp}`)**:
  - Strictly Layer 1 graphics entrypoints resolved dynamically via `dlopen(..., RTLD_NOLOAD | RTLD_LAZY)` + `dlsym` — zero `DT_NEEDED` linkage against `libEGL.so`, `libGLESv2.so`, `libGLESv3.so`, `libvulkan.so`, or `libminecraftpe.so`, and zero `libminecraftpe.so` hooks/offsets.
  - **Vulkan Hooks**: `vkGetDeviceProcAddr`, `vkGetInstanceProcAddr`, and exported `vkQueuePresentKHR` (with `thread_local` anti-double-count guard); wraps `vkQueuePresentKHR`, `vkCmdDraw*`, `vkCreateRenderPass*`, `vkDestroyRenderPass`, and `vkCmdBeginRenderPass*`. Tracks `VkRenderPass -> hasColorAttachment` and enforces `VK_SUBPASS_CONTENTS_INLINE` so `vkCmdClearAttachments` never touches depth-only, secondary-command-buffer, or untracked render passes.
  - **OpenGL ES / EGL Hooks**: Respects `coexistence.yield_gles_hooks` (e.g., `libbedrock_sodium.so`) by installing zero EGL/GLES hooks when yielding. Otherwise attaches `eglSwapBuffers` and deduplicated `glDraw*` across `libGLESv2.so`/`libGLESv3.so`, with full 4-state GL save/restore (`GL_DRAW_FRAMEBUFFER_BINDING`, `GL_COLOR_CLEAR_VALUE`, `GL_COLOR_WRITEMASK`, `GL_SCISSOR_TEST`) for FBO 0 `#000000` blackout clear.
  - **ANR-Safe Pacing & Clean Teardown**: Interruptible CV waits sliced `<= 20 ms` (hard-capped `<= 250 ms`), instant pass-through flip + bounded in-flight drain + `pl::memory::HookHandle` unhook on `uninstall()`.
- [x] **Mod Lifecycle & Unified Worker (`src/mod/`)**:
  - `ConfigSchema.hpp`: Full v2 `pl::config::Schema<T>` metadata specializations verified with `static_assert(pl::config::TypedConfig<bo::OptimizerConfig>)`.
  - `BedrockOptimizerMod.{hpp,cpp}`: One-shot `safe_mode.reset_strikes_now` handling in `load()`, initial probe + Layer 1 hook installation in `enable()`, single unified joinable CV-cancellable worker handling boot grace, `probe_report.json`, idempotent post-grace late-attach, periodic `telemetry_snapshot.json` writes, and periodic `logcat` telemetry summaries.
- [x] **Host Unit Tests (6/6 passing) & L1 Packaging Verification**:
  - `test_config`, `test_safe_mode`, `test_maps_probe`, `test_frame_telemetry`, `test_frame_pacer`, `test_headless_policy` all compiled with `-Wall -Wextra -Wpedantic -Werror`.
  - `scripts/package.sh` parses `MOD_VERSION` dynamically from `CMakeLists.txt`, verifies `AArch64`, 16 KB `PT_LOAD` alignment on every segment, `PLGetModRegistration` export, zero graphics/game `DT_NEEDED`, `.levipack` archive layout, and `SHA256SUMS.txt`.

### Milestone L0 (`v0.1.0`) Deliverables (Completed & Merged in PR #1)
- [x] Zero-hook native ARM64 foundation, portable C++20 core, typed config/schema v1, 2-strike boot-grace Safe Mode, read-only `/proc/self/maps` probe, POSIX `.levipack` packaging, and GitHub Actions CI.

### Upcoming Roadmap
- **Milestone L2 (`v0.3.0`)**: Version-safe engine diagnostics & targeted CPU/tick/allocation telemetry across Vulkan and OpenGL ES devices, guarded by Safe Mode and coexistence rules.
- **Milestone L3+**: Independently toggleable, benchmark-verified singleplayer and private-SMP optimizations.
