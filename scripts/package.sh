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

STAGE_LAUNCHER=0

die() {
    echo "ERROR: $*" >&2
    exit 1
}

usage() {
    echo "Usage: $0 [--stage-launcher]"
}

parse_args() {
    while [[ $# -gt 0 ]]; do
        case "$1" in
            --stage-launcher)
                STAGE_LAUNCHER=1
                shift
                ;;
            -h|--help)
                usage
                exit 0
                ;;
            *)
                usage >&2
                die "Unknown argument: $1"
                ;;
        esac
    done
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

package_profile_levipack() {
    local profile="$1"
    local built_so="$2"
    local manifest_json="$3"
    local cfg_dir="$4"
    local out_pack="$5"

    local stage_root="${ANDROID_BUILD_DIR}/package-${profile}"
    local stage_mod="${stage_root}/${MOD_ID}"

    rm -rf "${stage_root}"
    mkdir -p "${stage_mod}/config"
    cp -f "${built_so}" "${stage_mod}/lib${MOD_ID}.so"
    cp -f "${manifest_json}" "${stage_mod}/manifest.json"
    cp -f "${cfg_dir}/config.json" "${stage_mod}/config/config.json"
    cp -f "${cfg_dir}/config.schema.json" "${stage_mod}/config/config.schema.json"

    rm -f "${out_pack}"
    cmake -E chdir "${stage_root}" cmake -E tar "cf" "${out_pack}" --format=zip "${MOD_ID}"

    # Verify exact .levipack internal layout and embedded profile match expectations.
    local zip_listing
    zip_listing="$(unzip -Z1 "${out_pack}")"
    for required_entry in \
        "${MOD_ID}/lib${MOD_ID}.so" \
        "${MOD_ID}/manifest.json" \
        "${MOD_ID}/config/config.json" \
        "${MOD_ID}/config/config.schema.json"; do
        if ! grep -Fxq "${required_entry}" <<< "${zip_listing}"; then
            echo "${zip_listing}" >&2
            die "Missing expected .levipack entry (${profile}): ${required_entry}"
        fi
    done

    local embedded_profile
    embedded_profile="$(unzip -p "${out_pack}" "${MOD_ID}/config/config.json" | sed -nE 's/^[[:space:]]*"profile"[[:space:]]*:[[:space:]]*"([^"]+)".*/\1/p' | head -n 1)"
    if [[ "${embedded_profile}" != "${profile}" ]]; then
        die "Embedded profile mismatch in ${out_pack}: expected '${profile}', got '${embedded_profile}'"
    fi
}

stage_launcher_flavor() {
    local profile="$1"
    local built_so="$2"
    local manifest_json="$3"
    local cfg_dir="$4"
    local dst_dir="${REPO_ROOT}/launcher/app/src/${profile}/assets/bundled_mod"

    rm -rf "${dst_dir}"
    mkdir -p "${dst_dir}/config"
    cp -f "${built_so}" "${dst_dir}/lib${MOD_ID}.so"
    cp -f "${manifest_json}" "${dst_dir}/manifest.json"
    cp -f "${cfg_dir}/config.json" "${dst_dir}/config/config.json"
    cp -f "${cfg_dir}/config.schema.json" "${dst_dir}/config/config.schema.json"

    echo "    Staged ${profile} bundled mod assets -> ${dst_dir}"
}

main() {
    parse_args "$@"

    require_cmd cmake
    require_cmd ninja
    require_cmd sha256sum
    require_cmd unzip

    local ndk_home
    ndk_home="$(resolve_ndk_home)"
    local toolchain_file="${ndk_home}/build/cmake/android.toolchain.cmake"
    [[ -f "${toolchain_file}" ]] || die "Missing CMake Android toolchain file: ${toolchain_file}"

    echo "==> Using Android NDK: ${ndk_home}"
    echo "==> Packaging ${MOD_ID} v${MOD_VERSION} (${ANDROID_ABI}, profiles: client + host)"

    echo "==> [1/4] Building host config_generator and emitting client + host canonical configs..."
    cmake -S "${REPO_ROOT}" -B "${HOST_BUILD_DIR}" -G Ninja \
        -DBO_BUILD_HOST_TESTS=ON \
        -DBO_BUILD_ANDROID_MOD=OFF
    cmake --build "${HOST_BUILD_DIR}" --target config_generator

    local config_gen_bin="${HOST_BUILD_DIR}/config_generator"
    [[ -x "${config_gen_bin}" ]] || die "Missing built config_generator binary: ${config_gen_bin}"

    local client_config_dir="${HOST_BUILD_DIR}/generated-config-client"
    local host_config_dir="${HOST_BUILD_DIR}/generated-config-host"
    rm -rf "${client_config_dir}" "${host_config_dir}"
    "${config_gen_bin}" "${client_config_dir}" --profile client
    "${config_gen_bin}" "${host_config_dir}" --profile host

    for cfg_dir in "${client_config_dir}" "${host_config_dir}"; do
        [[ -f "${cfg_dir}/config.json" ]] || die "Missing generated config.json in ${cfg_dir}"
        [[ -f "${cfg_dir}/config.schema.json" ]] || die "Missing generated config.schema.json in ${cfg_dir}"
    done

    echo "==> [2/4] Configuring and building Android ${ANDROID_ABI} (${ANDROID_PLATFORM}, ${ANDROID_STL})..."
    cmake -S "${REPO_ROOT}" -B "${ANDROID_BUILD_DIR}" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="${toolchain_file}" \
        -DANDROID_ABI="${ANDROID_ABI}" \
        -DANDROID_PLATFORM="${ANDROID_PLATFORM}" \
        -DANDROID_STL="${ANDROID_STL}" \
        -DCMAKE_BUILD_TYPE=Release \
        -DBO_BUILD_HOST_TESTS=OFF \
        -DBO_BUILD_ANDROID_MOD=ON \
        -DLEVI_PACKAGE_CONFIG_DIR="${client_config_dir}"
    cmake --build "${ANDROID_BUILD_DIR}" --target levi_package

    local built_so="${ANDROID_BUILD_DIR}/lib${MOD_ID}.so"
    local built_manifest="${ANDROID_BUILD_DIR}/manifest.json"
    [[ -f "${built_so}" ]] || die "Expected built library not found: ${built_so}"
    [[ -f "${built_manifest}" ]] || die "Expected generated manifest.json not found: ${built_manifest}"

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

    echo "==> [4/4] Staging dual client + host .levipack archives and SHA256SUMS.txt into dist/..."
    mkdir -p "${DIST_DIR}"
    rm -f "${DIST_DIR}/${MOD_ID}-"*"-${ANDROID_ABI}"*.levipack

    local dist_client_pack="${DIST_DIR}/${MOD_ID}-${MOD_VERSION}-${ANDROID_ABI}-client.levipack"
    local dist_host_pack="${DIST_DIR}/${MOD_ID}-${MOD_VERSION}-${ANDROID_ABI}-host.levipack"

    package_profile_levipack "client" "${built_so}" "${built_manifest}" "${client_config_dir}" "${dist_client_pack}"
    package_profile_levipack "host" "${built_so}" "${built_manifest}" "${host_config_dir}" "${dist_host_pack}"

    (
        cd "${DIST_DIR}"
        sha256sum "$(basename "${dist_client_pack}")" "$(basename "${dist_host_pack}")" > SHA256SUMS.txt
        sha256sum -c SHA256SUMS.txt
    )

    if [[ "${STAGE_LAUNCHER}" -eq 1 ]]; then
        echo "==> Staging bundled_mod assets into launcher/app/src/{client,host}/assets/bundled_mod/..."
        stage_launcher_flavor "client" "${built_so}" "${built_manifest}" "${client_config_dir}"
        stage_launcher_flavor "host" "${built_so}" "${built_manifest}" "${host_config_dir}"
    fi

    echo "==> Packaging complete:"
    echo "    - ${dist_client_pack}"
    echo "    - ${dist_host_pack}"
}

main "$@"
