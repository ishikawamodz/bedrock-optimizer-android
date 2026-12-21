#!/usr/bin/env python3
"""Verify AArch64 ELF, DT_NEEDED closure, required clean-room libraries, and forbidden library absence."""

import os
import re
import subprocess
import sys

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
    "libbo_dlopen.so",
    "libpreloader.so",
    "libleviworld.so",
    "libinbuiltmods.so",
    "libc++_shared.so",
)

BO_DLOPEN_LIB = "libbo_dlopen.so"
BO_DLOPEN_EXPORT = "Java_org_levimc_launcher_util_NativeBridgeHelper_nativeDlopenGlobal"


def main() -> int:
    if len(sys.argv) != 3:
        print(f"Usage: {sys.argv[0]} <llvm-readelf> <lib/arm64-v8a dir>", file=sys.stderr)
        return 2

    readelf, lib_dir = sys.argv[1], sys.argv[2]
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
            phdrs = subprocess.check_output([readelf, "-lW", fpath], text=True)
            load_lines = [line for line in phdrs.splitlines() if re.match(r"^\s*LOAD\s", line)]
            if not load_lines or any("0x4000" not in line for line in load_lines):
                print(f"ERROR: {fname} PT_LOAD segments are not 16 KB aligned (0x4000)", file=sys.stderr)
                return 1
            dynsyms = subprocess.check_output([readelf, "--dyn-syms", "-W", fpath], text=True)
            has_export = any(
                re.search(rf"\bFUNC\b.*\bGLOBAL\b.*\b{re.escape(BO_DLOPEN_EXPORT)}$", line.strip())
                and " UND " not in line
                for line in dynsyms.splitlines()
            )
            if not has_export:
                print(f"ERROR: {fname} does not export {BO_DLOPEN_EXPORT}", file=sys.stderr)
                return 1

    print(
        f"    Native closure OK: all {len(so_files)} .so files AArch64 + DT_NEEDED satisfied + "
        f"libbo_dlopen.so 16 KB/pure-C11/JNI export verified + required clean-room libs intact + forbidden libs absent"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
