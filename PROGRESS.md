# PROGRESS.md — Bedrock Optimizer Android

## Current Status: Milestone L2A (`v0.3.0` — Host Manual `#000000` AMOLED Blackout Controls, Instant Wake & Read-Only ARM64 Engine Xref Resolver) — Complete

### Verified Upstream Pin & `0.2.3` vs `cc08b40a` ABI Audit
- **`LiteLDev/LeviLauncher-Android` `v1.7.8`** (`50d3eb447d63e9665eb04de89e894fd39049664f`):
  - Submodule `app/src/main/cpp/preloader` pinned at `cc08b40a31471d3e2dedb267f5f17b28da2b0604`.
  - Audited `0.2.3` (`92a5b2d4`) vs `cc08b40a` public headers (`include/pl/Input.hpp`, `include/pl/ModMenu.hpp`):
    - `Input.hpp`: Strictly additive (`DocumentResult`, `DocumentCallback`, `openDocument`, `PLRequestDocument`); `TouchEvent`, `TouchCallback`, `registerTouchCallback` are ABI-identical.
    - `ModMenu.hpp`: **ABI-breaking change in `struct pl::modmenu::ModuleInfo`** — `cc08b40a` adds `std::function<void(std::string_view, std::string_view, bool)> onKeybind;` to `ModuleInfo`, and `RegisterCppModule(const ModuleInfo&)` in `libpreloader.so` reads `info.onKeybind` unconditionally. Because `LeviLauncher v1.7.8` requires an enabled parent `ModuleInfo` matching `ButtonInfo::moduleId` for floating buttons to render (`ExternalModBridge.getExternalButton()` / `InbuiltOverlayManager.showExternalButtonsForModule()`), `CMakeLists.txt` was updated to pin `preloader-android` directly to `cc08b40a31471d3e2dedb267f5f17b28da2b0604`.
- **`LiteLDev/preloader-android` Tarball SHA256 (`cc08b40a`)**:
  `7cde0b815f91e1d428f8164f1bd5ea802dc96a07f1e0705140539eaf4838cb7a`
- **Android NDK**: `28.2.13676358`, ABI `arm64-v8a`, Platform `android-28`, STL `c++_shared`, 16 KB `PT_LOAD` alignment (`0x4000`)

### Milestone L2A (`v0.3.0`) Deliverables
- [x] **Config Schema `v4` (`Version.hpp`, `Config.{hpp,cpp}`, `ConfigSchema.hpp`)**:
  - Extended `HostConfig` with `trigger_mode` (`"manual"` default, or `"delay"`), `double_tap_to_wake` (`true`), `double_tap_window_ms` (`400`, clamped `[150, 1000]`), and `show_blackout_button` (`true`).
  - Extended `DiagnosticsConfig` with `dump_engine_probe` (`true`).
  - Smooth `v1/v2/v3 -> v4` upgrade parsing, clamping/validation, and exact `config.json` <-> `config.schema.json` parity.
- [x] **Manual/Delay Host Trigger Policy (`HeadlessPolicy.{hpp,cpp}`)**:
  - `"manual"` mode keeps menus/world 100% visible until explicitly engaged; `"delay"` mode preserves L1.1 `headless_delay_seconds` countdown while allowing early manual engage and restarting the menu window on manual wake.
  - Preserves zero-strobe preview policy (`perform_blackout_clear` only when `render_every_n_frames == 0`).
- [x] **Floating AMOLED Blackout Button & Double-Tap-to-Wake (`DoubleTapDetector.{hpp,cpp}`, `HostControls.{hpp,cpp}`)**:
  - Registers enabled parent module `"bedrock_optimizer.host_blackout"` + Click-behavior floating button `"bedrock_optimizer.blackout_btn"` (`"OLED"`) via verified `<pl/ModMenu.hpp>` APIs (immune to Java-side toggle desync after double-tap wake) plus ModMenu drawer toggle.
  - Registers `<pl/Input.hpp>` touch callback strictly gated behind `std::atomic<bool> mInputActive{false}` (non-consuming pass-through whenever inactive or blackout is off; double-tap within `double_tap_window_ms` and `<= 120 px` exits blackout immediately).
- [x] **Race-Free Instant Wake Pacer Interrupt & Clean Telemetry Transition Reset (`GraphicsHooks.{hpp,cpp}`, `FrameTelemetry.{hpp,cpp}`)**:
  - `setManualBlackout(bool)` updates frame action atomics, resets `FramePacer`, calls `FrameTelemetry::resetSamplesOnly()` (preserving cumulative presents/skipped draws), increments `mWakeEpoch`, and notifies `mPacerCv` (`< 1 ms` wake).
  - Pre-captured `mWakeEpoch` before reading `mCurrentFrameTargetFps` in both EGL and Vulkan present paths eliminates lost-wakeup races.
  - Added `manual_blackout_requested` and `host_trigger_mode` to `TelemetrySnapshot`, summary logs, and `telemetry_snapshot.json`.
- [x] **Zero-Root Read-Only Single-Pass ARM64 `ADRP+ADD` Engine Xref Resolver (`Arm64XrefResolver.{hpp,cpp}`, `EngineProbeRunner.{hpp,cpp}`)**:
  - Strictly read-only `O_RDONLY` + `mmap(PROT_READ, MAP_PRIVATE)` + RAII `munmap`/`close` (near-zero RSS footprint, zero `libminecraftpe.so` hooks or hardcoded offsets).
  - Single-pass `.rodata` + `.text` scan resolving `ADRP+ADD` (including `sh=1` and per-register clobber invalidation) and `ADR` xrefs, backward AArch64 prologue discovery (`PACIASP`/`BTI C`/`SUB SP`/`STP X29, X30`/`STP` callee-saved), bounded keyword string discovery (up to 24 strings per keyword), `rodata_only_no_direct_text_xref` classification, and atomic `data/engine_probe.json` output once after boot grace.
- [x] **Expanded Host CTest Suite (8/8 passing) & Android ARM64 Packaging Verification**:
  - Added `test_double_tap_detector` and `test_arm64_xref_resolver`, updated `test_config`, `test_headless_policy`, and `test_frame_telemetry`, and verified `bedrock_optimizer-0.3.0-arm64-v8a.levipack` (`AArch64`, 16 KB `PT_LOAD`, zero graphics/`libminecraftpe.so` `DT_NEEDED`, `PLGetModRegistration` export).

### Completed Earlier Milestones
- **Milestone L1.1 (`v0.2.1`, PR #3)**: Host startup menu delay (`headless_delay_seconds`, schema v3), zero-strobe preview policy, and two-tier `Sodium+`/`BedrockTools` coexistence (`eglSwapBuffers` at `HookPriority::Lowest`).
- **Milestone L1 (`v0.2.0`, PR #2)**: Dynamic dual Vulkan/GLES Layer 1 hook engine, zero-alloc rolling frame telemetry, client hybrid frame pacer, ANR-safe host headless bypass + `#000000` blackout, and non-root Safe Mode reset.
- **Milestone L0 (`v0.1.0`, PR #1)**: Zero-hook native ARM64 foundation, portable C++20 core, typed config/schema v1, 2-strike boot-grace Safe Mode, read-only `/proc/self/maps` probe, POSIX `.levipack` packaging, and GitHub Actions CI.

### Upcoming Roadmap
- **Milestone L2B (`v0.3.1+`)**: Leverage verified `data/engine_probe.json` findings from real devices for version-safe engine telemetry and targeted optimizations, each guarded by Safe Mode and coexistence rules.
