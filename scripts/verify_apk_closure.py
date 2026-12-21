#!/usr/bin/env python3
"""Verify AArch64 ELF, DT_NEEDED closure, 16 KB alignment, and libgxcore.so symbol resolution."""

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


def main() -> int:
    if len(sys.argv) != 3:
        print(f"Usage: {sys.argv[0]} <llvm-readelf> <lib/arm64-v8a dir>", file=sys.stderr)
        return 2

    readelf, lib_dir = sys.argv[1], sys.argv[2]
    so_files = sorted(f for f in os.listdir(lib_dir) if f.endswith(".so"))
    so_set = set(so_files)
    print(f"    lib/arm64-v8a/ libraries ({len(so_files)}): {', '.join(so_files)}")

    for required in ("libgxcore.so", "libdiscord_partner_sdk.so", "libpreloader.so", "libc++_shared.so"):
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

    gx_path = os.path.join(lib_dir, "libgxcore.so")
    gx_syms = subprocess.check_output([readelf, "--dyn-syms", "-W", gx_path], text=True)
    if "JNI_OnLoad" not in gx_syms:
        print("ERROR: libgxcore.so does not export JNI_OnLoad", file=sys.stderr)
        return 1

    gx_req = set()
    for line in gx_syms.splitlines():
        parts = line.split()
        if len(parts) >= 8 and parts[6] == "UND":
            sym = parts[7]
            if sym.startswith("Discord_") or sym == "__emutls_get_address":
                gx_req.add(sym)

    stub_path = os.path.join(lib_dir, "libdiscord_partner_sdk.so")
    stub_syms = subprocess.check_output([readelf, "--dyn-syms", "-W", stub_path], text=True)
    stub_defined = set()
    for line in stub_syms.splitlines():
        parts = line.split()
        if len(parts) >= 8 and parts[6] != "UND":
            stub_defined.add(parts[7].split("@")[0])

    unresolved = sorted(gx_req - stub_defined)
    if unresolved:
        print(
            f"ERROR: libgxcore.so symbols missing from libdiscord_partner_sdk.so ({len(unresolved)}): {unresolved[:10]}",
            file=sys.stderr,
        )
        return 1

    stub_phdrs = subprocess.check_output([readelf, "-l", stub_path], text=True)
    stub_loads = [line for line in stub_phdrs.splitlines() if re.match(r"^\s*LOAD\s", line)]
    if not stub_loads or any("0x4000" not in line for line in stub_loads):
        print("ERROR: libdiscord_partner_sdk.so is not 16 KB aligned", file=sys.stderr)
        return 1

    print(
        f"    Native closure OK: all {len(so_files)} .so files AArch64 + DT_NEEDED satisfied + "
        f"{len(gx_req)}/{len(gx_req)} libgxcore.so imports resolved"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
