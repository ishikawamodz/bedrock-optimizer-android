# GEMINI.md — Bedrock Optimizer Android Rules

## Project Identity
- **Repo**: `ishikawamodz/bedrock-optimizer-android` (Apache-2.0, 100% clean-room).
- **Scope**: Performance-only native C++20 mod + dual-flavor Android launcher. Zero cheats/exploits, zero Play Store / MSAL license bypasses, zero GPL-3.0 / AGPL code.

## Pinned Toolchain & ABI
- **Toolchain**: JDK `21`, Android NDK `28.2.13676358`, CMake `3.22.1`, Ninja, `arm64-v8a` only.
- **Android / C++**: API `28` min / `35` target / `36` compile, C++20, `ANDROID_STL=c++_shared`, 16 KB page alignment (`-Wl,-z,max-page-size=16384`).
- **Warnings**: `-Wall -Wextra -Wpedantic -Werror` on `core/` and `src/`.

## Launcher ABI & Flavors
- Keep `namespace 'org.levimc.launcher'` for all `Java_org_levimc_launcher_*` JNI bindings.
- Flavor `applicationId`s: `com.bedrockoptimizer.client` (`client`) and `com.bedrockoptimizer.host` (`host`), using `${applicationId}.fileprovider` for side-by-side installs.
- Zero Firebase, Crashlytics, `google-services`, or private Discord AAR (use clean-room `libdiscord_partner_sdk.so` stub).

## Native Mod Rules
- Include only public `<pl/...>` headers from pinned `preloader-android` (`cc08b40a`).
- Resolve Vulkan/EGL/GLES dynamically via `dlopen(RTLD_NOLOAD)+dlsym`; zero graphics or `libminecraftpe.so` `DT_NEEDED` dependencies, and never hook `glViewport`.
- Preserve two-tier `Sodium+` / `BedrockTools` coexistence (`eglSwapBuffers` at `HookPriority::Lowest`) and 2-strike boot-grace Safe Mode.

## Agent Token-Efficiency Rules
1. Never run `gh run watch` — push and let the user check GitHub Actions in the browser.
2. Never print raw `dexdump`, `llvm-objdump`, `readelf`, or full Gradle logs to stdout — redirect to `/tmp/` and filter to <= 150 lines.
3. Run targeted local checks/tests only; let CI run the full dual-APK matrix.
4. Do not rewrite `README.md`, `PROGRESS.md`, or `CHANGELOG.md` during small bugfixes unless explicitly asked.
