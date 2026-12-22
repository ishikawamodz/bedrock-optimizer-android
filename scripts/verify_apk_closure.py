#!/usr/bin/env python3
"""Verify AArch64 ELF, DT_NEEDED closure, required clean-room libraries, and forbidden library absence."""

import os
import re
import subprocess
import sys
import zipfile

ANDROID_SYSTEM_LIBS = {
    "libc.so",
    "libm.so",
    "libdl.so",
    "liblog.so",
    "libandroid.so",
    "libz.so",
    "libEGL.so",
    "libGLESv2.so",
    "libGLESv3.so",
    "libvulkan.so",
    "libOpenSLES.so",
    "libaaudio.so",
    "libjnigraphics.so",
    "libmediandk.so",
    "libnativewindow.so",
    "libstdc++.so",
}

FORBIDDEN_LIBS = (
    "libgxcore.so",
    "libdiscord_partner_sdk.so",
)

REQUIRED_LIBS = (
    "libbo_alloc_bridge.so",
    "libbo_dlopen.so",
    "libpreloader.so",
    "libleviworld.so",
    "libinbuiltmods.so",
    "libc++_shared.so",
)

BO_DLOPEN_LIB = "libbo_dlopen.so"
BO_DLOPEN_EXPORTS = (
    "Java_org_levimc_launcher_util_NativeBridgeHelper_nativeDlopenGlobal",
    "Java_org_levimc_launcher_util_NativeBridgeHelper_nativeLoadAllocBridge",
    "Java_org_levimc_launcher_util_NativeBridgeHelper_nativeBindAllocBridge",
    "Java_org_levimc_launcher_util_NativeBridgeHelper_nativeDisableAllocBridgeTracking",
)

BO_ALLOC_BRIDGE_LIB = "libbo_alloc_bridge.so"
BO_ALLOC_BRIDGE_EXPORTS = (
    "bo_alloc_bridge_bind",
    "bo_alloc_bridge_disable_tracking",
    "bo_alloc_bridge_get_state",
    "_Znwm",
    "_Znam",
    "_ZdlPv",
    "_ZdaPv",
)
BO_ALLOC_BRIDGE_FORBIDDEN_EXPORTS = (
    "malloc",
    "free",
)

VMRUNNER_DEX_TOKENS = (
    b"Lcom/pairip/VMRunner;",
    b"executeVM",
    b"getContext",
    b"invoke",
)


def has_defined_global_func(dynsyms: str, sym: str) -> bool:
    pattern = re.compile(rf"\bFUNC\b.*\bGLOBAL\b.*\s{re.escape(sym)}(?:@.*)?$")
    return any(
        pattern.search(line.strip()) and " UND " not in line
        for line in dynsyms.splitlines()
    )


def verify_16kb_alignment(readelf: str, fpath: str, fname: str) -> bool:
    phdrs = subprocess.check_output([readelf, "-lW", fpath], text=True)
    load_lines = [line for line in phdrs.splitlines() if re.match(r"^\s*LOAD\s", line)]
    if not load_lines or any("0x4000" not in line for line in load_lines):
        print(f"ERROR: {fname} PT_LOAD segments are not 16 KB aligned (0x4000)", file=sys.stderr)
        return False
    return True


def verify_vmrunner_dex(apk_path: str) -> bool:
    found = set()
    with zipfile.ZipFile(apk_path, "r") as zf:
        dex_entries = [name for name in zf.namelist() if re.match(r"^classes\d*\.dex$", name)]
        if not dex_entries:
            print(f"ERROR: No classes*.dex entries found in {apk_path}", file=sys.stderr)
            return False
        for entry in dex_entries:
            data = zf.read(entry)
            for token in VMRUNNER_DEX_TOKENS:
                if token in data:
                    found.add(token)
    missing = [token.decode("ascii") for token in VMRUNNER_DEX_TOKENS if token not in found]
    if missing:
        print(
            f"ERROR: {apk_path} DEX is missing kept com.pairip.VMRunner symbols: {missing}",
            file=sys.stderr,
        )
        return False
    return True


def main() -> int:
    if len(sys.argv) not in (3, 4):
        print(
            f"Usage: {sys.argv[0]} <llvm-readelf> <lib/arm64-v8a dir> [apk-path]",
            file=sys.stderr,
        )
        return 2

    readelf, lib_dir = sys.argv[1], sys.argv[2]
    apk_path = sys.argv[3] if len(sys.argv) == 4 else None
    so_files = sorted(f for f in os.listdir(lib_dir) if f.endswith(".so"))
    so_set = set(so_files)
    print(f"    lib/arm64-v8a/ libraries ({len(so_files)}): {', '.join(so_files)}")

    for forbidden in FORBIDDEN_LIBS:
        if forbidden in so_set:
            print(f"ERROR: Forbidden library present in lib/arm64-v8a/: {forbidden}", file=sys.stderr)
            return 1

    for required in REQUIRED_LIBS:
        if required not in so_set:
            print(f"ERROR: Required library missing from lib/arm64-v8a/: {required}", file=sys.stderr)
            return 1

    for fname in so_files:
        fpath = os.path.join(lib_dir, fname)
        hdr = subprocess.check_output([readelf, "-h", fpath], text=True)
        if "ELF64" not in hdr or "AArch64" not in hdr:
            print(f"ERROR: {fname} is not ELF64 AArch64", file=sys.stderr)
            return 1
        dyn = subprocess.check_output([readelf, "-d", fpath], text=True)
        needed = re.findall(r"\(NEEDED\).*Shared library:\s*\[([^\]]+)\]", dyn)
        missing = [lib for lib in needed if lib not in ANDROID_SYSTEM_LIBS and lib not in so_set]
        if missing:
            print(f"ERROR: {fname} has unsatisfied DT_NEEDED libraries: {missing}", file=sys.stderr)
            return 1

        if fname == BO_DLOPEN_LIB:
            if "libc++_shared.so" in needed:
                print(f"ERROR: {fname} must not depend on libc++_shared.so (DT_NEEDED={needed})", file=sys.stderr)
                return 1
            if not verify_16kb_alignment(readelf, fpath, fname):
                return 1
            dynsyms = subprocess.check_output([readelf, "--dyn-syms", "-W", fpath], text=True)
            for export in BO_DLOPEN_EXPORTS:
                if not has_defined_global_func(dynsyms, export):
                    print(f"ERROR: {fname} does not export {export}", file=sys.stderr)
                    return 1

        if fname == BO_ALLOC_BRIDGE_LIB:
            if "libc++_shared.so" in needed:
                print(f"ERROR: {fname} must not depend on libc++_shared.so (DT_NEEDED={needed})", file=sys.stderr)
                return 1
            if not verify_16kb_alignment(readelf, fpath, fname):
                return 1
            if not re.search(r"\(FLAGS_1\).*\bGLOBAL\b", dyn):
                print(f"ERROR: {fname} is missing DF_1_GLOBAL (-Wl,-z,global)", file=sys.stderr)
                return 1
            dynsyms = subprocess.check_output([readelf, "--dyn-syms", "-W", fpath], text=True)
            for export in BO_ALLOC_BRIDGE_EXPORTS:
                if not has_defined_global_func(dynsyms, export):
                    print(f"ERROR: {fname} does not export {export}", file=sys.stderr)
                    return 1
            for forbidden_export in BO_ALLOC_BRIDGE_FORBIDDEN_EXPORTS:
                if has_defined_global_func(dynsyms, forbidden_export):
                    print(f"ERROR: {fname} must not export {forbidden_export}", file=sys.stderr)
                    return 1

    if apk_path is not None and not verify_vmrunner_dex(apk_path):
        return 1

    vmrunner_msg = " + com.pairip.VMRunner DEX verified" if apk_path is not None else ""
    print(
        f"    Native closure OK: all {len(so_files)} .so files AArch64 + DT_NEEDED satisfied + "
        f"libbo_alloc_bridge.so/libbo_dlopen.so 16 KB/pure-C11/exports verified + "
        f"required clean-room libs intact + forbidden libs absent{vmrunner_msg}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
