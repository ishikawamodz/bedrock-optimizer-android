#!/usr/bin/env bash
set -euo pipefail

readonly REQUIRED_NDK_VERSION="28.2.13676358"
readonly ANDROID_ABI="arm64-v8a"
readonly ANDROID_PLATFORM="android-28"
readonly ANDROID_STL="c++_shared"
readonly MOD_ID="bedrock_optimizer"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

# Single source of truth for version from CMakeLists.txt.
MOD_VERSION="$(sed -nE 's/^project\(bedrock_optimizer VERSION ([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' "${REPO_ROOT}/CMakeLists.txt" | head -n 1)"
if [[ -z "${MOD_VERSION}" ]]; then
    echo "ERROR: Unable to parse MOD_VERSION from ${REPO_ROOT}/CMakeLists.txt" >&2
    exit 1
fi
readonly MOD_VERSION

HOST_BUILD_DIR="${REPO_ROOT}/build-host-config"
ANDROID_BUILD_DIR="${REPO_ROOT}/build-${ANDROID_ABI}"
DIST_DIR="${REPO_ROOT}/dist"

die() {
    echo "ERROR: $*" >&2
    exit 1
}

require_cmd() {
    command -v "$1" >/dev/null 2>&1 || die "Required command '$1' not found on PATH."
}

resolve_ndk_home() {
    local candidate=""

    if [[ -n "${ANDROID_NDK_HOME:-}" && -d "${ANDROID_NDK_HOME}" ]]; then
        candidate="${ANDROID_NDK_HOME}"
    elif [[ -n "${ANDROID_HOME:-}" && -d "${ANDROID_HOME}/ndk/${REQUIRED_NDK_VERSION}" ]]; then
        candidate="${ANDROID_HOME}/ndk/${REQUIRED_NDK_VERSION}"
    elif [[ -n "${ANDROID_SDK_ROOT:-}" && -d "${ANDROID_SDK_ROOT}/ndk/${REQUIRED_NDK_VERSION}" ]]; then
        candidate="${ANDROID_SDK_ROOT}/ndk/${REQUIRED_NDK_VERSION}"
    else
        die "Android NDK ${REQUIRED_NDK_VERSION} not found. Install via 'sdkmanager \"ndk;${REQUIRED_NDK_VERSION}\"' or set ANDROID_NDK_HOME / ANDROID_HOME."
    fi

    candidate="$(cd "${candidate}" && pwd)"

    local props_file="${candidate}/source.properties"
    if [[ ! -f "${props_file}" ]]; then
        die "Invalid Android NDK directory (missing source.properties): ${candidate}"
    fi

    local detected_rev
    detected_rev="$(awk -F'=' '/^Pkg\.Revision/{gsub(/[[:space:]]/, "", $2); print $2}' "${props_file}")"
    if [[ "${detected_rev}" != "${REQUIRED_NDK_VERSION}" && "${BO_ALLOW_UNPINNED_NDK:-0}" != "1" ]]; then
        die "Android NDK version mismatch: found '${detected_rev}' at ${candidate}, expected '${REQUIRED_NDK_VERSION}'. Set BO_ALLOW_UNPINNED_NDK=1 only for diagnostics."
    fi

    echo "${candidate}"
}

resolve_readelf() {
    local ndk_home="$1"
    local candidate
    for candidate in "${ndk_home}"/toolchains/llvm/prebuilt/*/bin/llvm-readelf; do
        if [[ -x "${candidate}" ]]; then
            echo "${candidate}"
            return
        fi
    done
    if command -v llvm-readelf >/dev/null 2>&1; then
        command -v llvm-readelf
        return
    fi
    if command -v readelf >/dev/null 2>&1; then
        command -v readelf
        return
    fi
    die "Neither llvm-readelf nor readelf found to verify AArch64 ELF output."
}

main() {
    require_cmd cmake
    require_cmd ninja
    require_cmd sha256sum
    require_cmd unzip

    local ndk_home
    ndk_home="$(resolve_ndk_home)"
    local toolchain_file="${ndk_home}/build/cmake/android.toolchain.cmake"
    [[ -f "${toolchain_file}" ]] || die "Missing CMake Android toolchain file: ${toolchain_file}"

    echo "==> Using Android NDK: ${ndk_home}"
    echo "==> Packaging ${MOD_ID} v${MOD_VERSION} (${ANDROID_ABI})"

    echo "==> [1/4] Building host config_generator and emitting canonical config files..."
    cmake -S "${REPO_ROOT}" -B "${HOST_BUILD_DIR}" -G Ninja \
        -DBO_BUILD_HOST_TESTS=ON \
        -DBO_BUILD_ANDROID_MOD=OFF
    cmake --build "${HOST_BUILD_DIR}" --target levi_generate_config

    local generated_config_dir="${HOST_BUILD_DIR}/generated-config"
    [[ -f "${generated_config_dir}/config.json" ]] || die "Missing generated config.json"
    [[ -f "${generated_config_dir}/config.schema.json" ]] || die "Missing generated config.schema.json"

    echo "==> [2/4] Configuring and building Android ${ANDROID_ABI} (${ANDROID_PLATFORM}, ${ANDROID_STL})..."
    cmake -S "${REPO_ROOT}" -B "${ANDROID_BUILD_DIR}" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="${toolchain_file}" \
        -DANDROID_ABI="${ANDROID_ABI}" \
        -DANDROID_PLATFORM="${ANDROID_PLATFORM}" \
        -DANDROID_STL="${ANDROID_STL}" \
        -DCMAKE_BUILD_TYPE=Release \
        -DBO_BUILD_HOST_TESTS=OFF \
        -DBO_BUILD_ANDROID_MOD=ON \
        -DLEVI_PACKAGE_CONFIG_DIR="${generated_config_dir}"
    cmake --build "${ANDROID_BUILD_DIR}" --target levi_package

    local built_so="${ANDROID_BUILD_DIR}/lib${MOD_ID}.so"
    local built_pack="${ANDROID_BUILD_DIR}/${MOD_ID}-${MOD_VERSION}-${ANDROID_ABI}.levipack"
    [[ -f "${built_so}" ]] || die "Expected built library not found: ${built_so}"
    [[ -f "${built_pack}" ]] || die "Expected .levipack not found: ${built_pack}"

    echo "==> [3/4] Verifying AArch64 ELF architecture, 16 KB alignment, exports, and L1 guardrails..."
    local readelf_bin
    readelf_bin="$(resolve_readelf "${ndk_home}")"

    local elf_header
    elf_header="$("${readelf_bin}" -h "${built_so}")"
    if ! grep -q "AArch64" <<< "${elf_header}"; then
        echo "${elf_header}" >&2
        die "Built library ${built_so} is not an AArch64 ELF binary."
    fi

    local program_headers
    program_headers="$("${readelf_bin}" -l "${built_so}")"
    local bad_load
    bad_load="$(grep -E "^[[:space:]]*LOAD[[:space:]]" <<< "${program_headers}" | grep -v "0x4000" || true)"
    if [[ -n "${bad_load}" ]] || ! grep -E -q "^[[:space:]]*LOAD[[:space:]]" <<< "${program_headers}"; then
        echo "${program_headers}" >&2
        die "Built library ${built_so} has PT_LOAD segment(s) without 16 KB (0x4000) alignment."
    fi

    local dyn_section
    dyn_section="$("${readelf_bin}" -d "${built_so}")"
    local forbidden_needed='libEGL\.so|libGLESv2\.so|libGLESv3\.so|libvulkan\.so|libminecraftpe\.so|libdobby\.so'
    if grep -E -q "${forbidden_needed}" <<< "${dyn_section}"; then
        grep -E "${forbidden_needed}" <<< "${dyn_section}" >&2
        die "Forbidden DT_NEEDED library detected in L1 binary: ${built_so}"
    fi

    local dyn_syms
    dyn_syms="$("${readelf_bin}" --dyn-syms "${built_so}")"
    if ! grep -q "PLGetModRegistration" <<< "${dyn_syms}"; then
        die "Built library ${built_so} does not export PLGetModRegistration."
    fi

    # Verify Layer 1 uses dynamic dlsym + public pl::memory::hook (no direct EGL/GLES/Vulkan/minecraftpe/Dobby/Gloss imports).
    local forbidden_dyn_syms='DobbyHook|GlossHook|GlossHookAddr|eglSwapBuffers|vkQueuePresentKHR|libminecraftpe'
    if grep -E -q "${forbidden_dyn_syms}" <<< "${dyn_syms}"; then
        grep -E "${forbidden_dyn_syms}" <<< "${dyn_syms}" >&2
        die "Forbidden direct graphics/hook/game symbol detected in dynamic symbol table: ${built_so}"
    fi

    echo "==> [4/4] Staging .levipack and SHA256SUMS.txt into dist/..."
    mkdir -p "${DIST_DIR}"
    rm -f "${DIST_DIR}/${MOD_ID}-"*"-${ANDROID_ABI}.levipack"
    local dist_pack="${DIST_DIR}/${MOD_ID}-${MOD_VERSION}-${ANDROID_ABI}.levipack"
    cp -f "${built_pack}" "${dist_pack}"

    # Verify exact .levipack internal layout matches LeviLauncher expectations.
    local zip_listing
    zip_listing="$(unzip -Z1 "${dist_pack}")"
    for required_entry in \
        "${MOD_ID}/lib${MOD_ID}.so" \
        "${MOD_ID}/manifest.json" \
        "${MOD_ID}/config/config.json" \
        "${MOD_ID}/config/config.schema.json"; do
        if ! grep -Fxq "${required_entry}" <<< "${zip_listing}"; then
            echo "${zip_listing}" >&2
            die "Missing expected .levipack entry: ${required_entry}"
        fi
    done

    (
        cd "${DIST_DIR}"
        sha256sum "$(basename "${dist_pack}")" > SHA256SUMS.txt
        sha256sum -c SHA256SUMS.txt
    )

    echo "==> Packaging complete: ${dist_pack}"
}

main "$@"
