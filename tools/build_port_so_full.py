#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Cross-compile the full (no fail-closed) A7R4A 1.11 port with Zig 0.14.1.

Input:  rev2/main/port/src/** (port_sources_full.py)
        inputs/r4a_111/rootfs/lib/{libc,libdl,libpthread}-2.11.2.so (read-only sysroot)
Output: rev2/main/port/build/addon_a7r4a_stage{1,2}.so + build_manifest.json
No device I/O and no execution of the built objects.
"""
from __future__ import annotations

import hashlib
import json
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
MAIN = HERE.parent
WS = MAIN.parents[1]
ANALYSIS = WS.parent
PORT = MAIN / "port"
SRC = PORT / "src"
BUILD = PORT / "build"
ZIG = ANALYSIS / "a9_astra_port_20261120" / "toolchain" / "zig-x86_64-windows-0.14.1" / "zig.exe"
SYSLIB = WS / "inputs" / "r4a_111" / "rootfs" / "lib"
LIBS = [SYSLIB / "libc-2.11.2.so", SYSLIB / "libdl-2.11.2.so", SYSLIB / "libpthread-2.11.2.so"]

DT_NULL, DT_NEEDED, DT_RELCOUNT, DT_RELACOUNT, DT_DEBUG = 0, 1, 0x6FFFFFFA, 0x6FFFFFF9, 21
DT_TEXTREL, DT_INIT_ARRAY = 22, 25

COMMON_SRCS = [
    SRC / "core" / "a7r3_sys.c",
    SRC / "core" / "a7r3_input.c",
    SRC / "modules" / "a7r3_shutter_sfx.c",
]
SRCS_BY_STAGE = {
    1: COMMON_SRCS + [SRC / "entries" / "a7r4_stage1.c"],
    2: COMMON_SRCS + [
        SRC / "modules" / "a7r3_native_tab7.c",
        SRC / "modules" / "a7r3_frame_mask.c",
        SRC / "modules" / "a7r3_gesture.c",
        SRC / "modules" / "a7r3_menu_touch.c",
        SRC / "modules" / "a7r4_dual_hud.c",
        SRC / "modules" / "a7r4_pbctx.c",
        SRC / "modules" / "a7r4_fb.c",
        SRC / "modules" / "a7r4_pb_focus.c",
        SRC / "modules" / "a7r4_lut.c",
        SRC / "modules" / "a7r4_focus_bracket.c",
        SRC / "modules" / "a7r4_kmod.c",
        SRC / "entries" / "a7r4_stage2.c",
    ],
}


def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def sections(d: bytes):
    assert d[:4] == b"\x7fELF" and d[4] == 1 and d[5] == 1
    shoff = struct.unpack_from("<I", d, 32)[0]
    shent = struct.unpack_from("<H", d, 46)[0]
    shnum = struct.unpack_from("<H", d, 48)[0]
    shstr = struct.unpack_from("<H", d, 50)[0]
    secs = [struct.unpack_from("<10I", d, shoff + i * shent) for i in range(shnum)]
    base = secs[shstr][4]
    out = []
    for f in secs:
        end = d.index(b"\0", base + f[0])
        out.append({"name": d[base + f[0]:end].decode("latin1"), "typ": f[1], "flags": f[2],
                    "addr": f[3], "off": f[4], "size": f[5], "link": f[6], "info": f[7]})
    return out


def dyn_entries(d: bytes):
    by = {s["name"]: s for s in sections(d)}
    dyn = by.get(".dynamic")
    if not dyn:
        return []
    out = []
    for i in range(dyn["size"] // 8):
        off = dyn["off"] + i * 8
        tag, val = struct.unpack_from("<iI", d, off)
        if tag == DT_NULL:
            break
        out.append((off, tag & 0xFFFFFFFF, val))
    return out


def dynsyms(d: bytes):
    secs = sections(d)
    by = {s["name"]: s for s in secs}
    tab = by.get(".dynsym")
    if not tab or not tab["size"]:
        return []
    strt = secs[tab["link"]]
    out = []
    for i in range(tab["size"] // 16):
        o = tab["off"] + i * 16
        sn, sv, ss, si, _so, sh = struct.unpack_from("<IIIBBH", d, o)
        if sn == 0:
            name = ""
        else:
            end = d.index(b"\0", strt["off"] + sn)
            name = d[strt["off"] + sn:end].decode("latin1")
        out.append({"name": name, "value": sv, "size": ss, "bind": si >> 4,
                    "type": si & 0xF, "shndx": sh})
    return out


def exported_names(path: Path):
    return {s["name"] for s in dynsyms(path.read_bytes()) if s["name"] and s["shndx"] != 0}


def fix_relcount(path: Path) -> int:
    d = bytearray(path.read_bytes())
    hits = [(off, tag) for off, tag, _val in dyn_entries(bytes(d)) if tag in (DT_RELCOUNT, DT_RELACOUNT)]
    for off, tag in hits:
        struct.pack_into("<i", d, off, DT_DEBUG)
    if hits:
        path.write_bytes(bytes(d))
    return len(hits)


def inspect_so(path: Path, allowed: set[str], libs: list[Path]):
    d = path.read_bytes()
    e_type, e_machine, _ver, _entry, _phoff, _shoff, e_flags = struct.unpack_from("<HHIIIII", d, 16)
    ents = dyn_entries(d)
    needed, relcount, relacount, textrel, init_array = [], 0, 0, False, False
    for _off, tag, val in ents:
        if tag == DT_NEEDED:
            needed.append(val)
        elif tag == DT_RELCOUNT:
            relcount += 1
        elif tag == DT_RELACOUNT:
            relacount += 1
        elif tag == DT_TEXTREL:
            textrel = True
        elif tag == DT_INIT_ARRAY and val:
            init_array = True
    by = {s["name"]: s for s in sections(d)}
    dynstr = by.get(".dynstr")
    needed_names = []
    if dynstr:
        for i in needed:
            end = d.index(b"\0", dynstr["off"] + i)
            needed_names.append(d[dynstr["off"] + i:end].decode("latin1"))
    syms = dynsyms(d)
    exports = sorted(s["name"] for s in syms if s["name"] and s["shndx"] != 0)
    und_strong = sorted({s["name"] for s in syms if s["name"] and s["shndx"] == 0 and s["bind"] != 2})
    und_weak = sorted({s["name"] for s in syms if s["name"] and s["shndx"] == 0 and s["bind"] == 2})
    missing = [n for n in und_strong if n not in allowed]
    eabi = (e_flags >> 24) & 0xFF
    checks = {
        "elf32": d[4] == 1 and d[5] == 1,
        "et_dyn": e_type == 3,
        "arm": e_machine == 40,
        "eabi5": eabi == 5,
        "soft_float": bool(e_flags & 0x200) and not bool(e_flags & 0x400),
        "no_relcount": relcount == 0 and relacount == 0,
        "no_textrel": not textrel,
        "needed_known_sonames": all(n in ("libc.so.6", "libdl.so.2", "libpthread.so.0") for n in needed_names),
        "needed_libc": "libc.so.6" in needed_names,
        "needed_libpthread": "libpthread.so.0" in needed_names,
        "strong_undef_resolved": not missing,
        "constructor_init_array": init_array,
    }
    return {
        "sha256": sha(d), "bytes": len(d), "e_type": e_type, "e_machine": e_machine,
        "e_flags": f"0x{e_flags:08x}", "eabi_version": eabi, "needed": needed_names,
        "relcount": relcount, "relacount": relacount, "textrel": textrel,
        "init_array": init_array, "exports_count": len(exports), "exports": exports,
        "undef_strong": und_strong, "undef_strong_missing_in_sysroot": missing,
        "undef_weak": und_weak, "checks": checks, "ok": all(checks.values()),
        "libs": [{"path": str(p), "sha256": sha(p.read_bytes()), "bytes": p.stat().st_size} for p in libs],
    }


def main() -> int:
    if not ZIG.is_file():
        raise SystemExit(f"zig not found: {ZIG}")
    for p in LIBS:
        if not p.is_file():
            raise SystemExit(f"missing sysroot lib {p}")
    for p in {s for v in SRCS_BY_STAGE.values() for s in v}:
        if not p.is_file():
            raise SystemExit(f"missing ported source {p}")
    if BUILD.exists() and any(BUILD.iterdir()):
        raise SystemExit(f"build dir non-empty: {BUILD}")
    BUILD.mkdir(parents=True, exist_ok=True)

    allowed = set()
    for p in LIBS:
        allowed |= exported_names(p)

    results = {}
    for stage, srcs in SRCS_BY_STAGE.items():
        out = BUILD / f"addon_a7r4a_stage{stage}.so"
        cmd = [str(ZIG), "cc", "-target", "arm-linux-gnueabi", "-mcpu=cortex_a9", "-mfloat-abi=soft",
               "-shared", "-fPIC", "-O2", "-nostdlib", "-ffreestanding", "-fno-builtin",
               "-fno-exceptions", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
               "-fvisibility=hidden",
               f"-I{SRC / 'core'}", f"-I{SRC / 'modules'}",
               "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
               "-Wl,-z,now", "-Wl,-Bsymbolic",
               "-Wl,--no-as-needed", "-o", str(out),
               *[str(s) for s in srcs], *[str(l) for l in LIBS]]
        print("[*] compiling stage", stage)
        r = subprocess.run(cmd, text=True, encoding="utf-8", errors="replace", capture_output=True)
        if r.returncode != 0:
            print(r.stdout[-4000:])
            print(r.stderr[-8000:], file=sys.stderr)
            raise SystemExit(f"stage{stage} compile failed ({r.returncode})")
        if r.stdout.strip():
            print(r.stdout[-2000:])
        if r.stderr.strip():
            print(f"[warn stage{stage}]\n" + r.stderr[-2000:])
        fixed = fix_relcount(out)
        info = inspect_so(out, allowed, LIBS)
        info["relcount_fixed"] = fixed
        info["path"] = str(out)
        info["sources"] = [str(s.relative_to(MAIN)) for s in srcs]
        info["fail_closed_markers"] = {
            m: out.read_bytes().count(m.encode()) for m in
            ("A7R4A_KMOD_DISABLED", "A7R4A_LUT_DISABLED", "A7R4A_DUAL_HUD_DISABLED",
             "A7R4A_FBPROBE_DISABLED", "A7R4A_PORT")
        }
        results[f"stage{stage}"] = info
        print(f"[stage{stage}] bytes={info['bytes']} ok={info['ok']} exports={info['exports_count']} "
              f"undef_strong={len(info['undef_strong'])} relcount_fixed={fixed} markers={info['fail_closed_markers']}")
        if not info["ok"]:
            print(json.dumps(info, ensure_ascii=False, indent=1))
            return 1
        if any(info["fail_closed_markers"].values()):
            print("ERROR: fail-closed marker remains in built object")
            return 1

    zig_ver = subprocess.run([str(ZIG), "version"], text=True, capture_output=True).stdout.strip()
    blob_header = SRC / "modules" / "a7r4_fl4_ko_blob.h"
    man = {
        "scope": "OFFLINE_STATIC_AND_CROSS_COMPILE_ONLY_NO_DEVICE_IO",
        "generated_by": str(Path(__file__).resolve()),
        "target": "ILCE-7RM4A FW 1.11",
        "zig": {"path": str(ZIG), "version": zig_ver},
        "sysroot_libs": [{"path": str(p), "sha256": sha(p.read_bytes()), "bytes": p.stat().st_size} for p in LIBS],
        "ko_blob_header_sha256": sha(blob_header.read_bytes()),
        "flags": "no A7R4A_PORT define; full modules enabled; -fvisibility=hidden -Wl,-z,now -Wl,-Bsymbolic",
        "builds": results,
    }
    mp = BUILD / "build_manifest.json"
    with open(mp, "x", encoding="utf-8") as f:
        json.dump(man, f, ensure_ascii=False, indent=1)
    print(f"[OK] {mp}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
