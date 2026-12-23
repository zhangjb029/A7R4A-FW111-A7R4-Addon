#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Build the A7R4A 1.11-adapted a7r4_fl4.ko and embedded blob header from the read-only upstream source.

Only local static inputs are read:
  - analysis/external_sources/a7r4-addon_20261223/addon/kmod/*
  - analysis/a7r4a_extra_menu_v527_fw111_20261207/inputs/nflasha3/av-cam.bin (R4A 1.11 av-cam)
No device I/O, no execution of the built module.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
WS = HERE.parents[2]                 # a7r4a_fw111_a7r4_addon_port_20261223
ANALYSIS = WS.parent
ROOT = ANALYSIS.parent
UP = ANALYSIS / "external_sources" / "a7r4-addon_20261223" / "addon" / "kmod"
AVCAM = ANALYSIS / "a7r4a_extra_menu_v527_fw111_20261207" / "inputs" / "nflasha3" / "av-cam.bin"
ZIG = ANALYSIS / "a9_astra_port_20261120" / "toolchain" / "zig-x86_64-windows-0.14.1" / "zig.exe"
OUT = HERE.parent / "kmod"

AVCAM_BASE = 0x635C6000
VERMAGIC = "vermagic=3.0.27_nl-rt106+ SMP preempt mod_unload ARMv7 "

# R4A 1.11 av-cam hook sites (VA). See r4a_hooks derivation script in this directory.
HOOKS = {
    "COORD_VA": 0x63DEDAFC,
    "GRID_VA": 0x63DF1654,
    "PGAMMA_VA": 0x63E1D36A,
    "GAMMA_SITE_VA": 0x63E2AC4C,
    "GAMMA_CAVE_VA": 0x639C00D0,
    "GAMMA_APPLY_R4": 0x63C36195,  # Thumb bit set (callee 0x63c36194)
}

FINGERPRINTS = {
    "COORD": (0x63DEDAFC, "23f506fa2846214600f0bdfb"),
    "GRID": (0x63DF1654, "38b50c46054650b101f19901"),
    "PGAMMA": (0x63E1D36A, "21464ff4c072c7f8240407f51f70"),
    "GAMMA_SITE": (0x63E2AC4C, "0bf6a2ba"),
    "GAMMA_CAVE": (0x639C00D0, "00" * 12),
}

CFLAGS_C = [
    "--target=arm-freestanding-eabi", "-mcpu=arm926ej_s", "-marm", "-mfloat-abi=soft",
    "-Os", "-ffreestanding", "-fno-builtin", "-fno-pic", "-fno-pie",
    "-fno-stack-protector", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
    "-fno-exceptions", "-fvisibility=hidden", "-Wall", "-Wno-unused-parameter",
]
CFLAGS_S = ["--target=arm-freestanding-eabi", "-marm"]


def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def write_new(path: Path, data: bytes):
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "xb") as f:
        f.write(data)


def replace_exact(text: str, old: str, new: str, count: int = 1) -> str:
    n = text.count(old)
    if n != count:
        raise RuntimeError(f"expected {count} occurrence(s) of {old!r}, found {n}")
    return text.replace(old, new, count)


def adapt_kmod_sources(src_dir: Path) -> dict:
    src_dir.mkdir(parents=True, exist_ok=True)
    fl4 = (UP / "a7r4_fl4.c").read_text(encoding="utf-8")
    stub = (UP / "a7r4_fl4_stub.c").read_text(encoding="utf-8")

    # ---- a7r4_fl4.c: addresses, original bytes, branch patch ----
    fl4 = replace_exact(fl4,
        "#define COORD_VA        0x63dd710eu\n"
        "#define GRID_VA         0x63dda724u\n"
        "#define PGAMMA_VA       0x63e068ccu\n"
        "#define GAMMA_SITE_VA   0x63e130f4u\n",
        "/* A7R4A v1.11 av-cam.bin (base 0x635c6000) hook addresses (R4A analog sites). */\n"
        "#define COORD_VA        0x63dedafcu\n"
        "#define GRID_VA         0x63df1654u\n"
        "#define PGAMMA_VA       0x63e1d36au\n"
        "#define GAMMA_SITE_VA   0x63e2ac4cu\n")
    # replace cave definition/comment block
    old_cave = (
        "/* 0x640ac000 is inside av-cam's 5 MB .bss (zero-filled data used at runtime);\n"
        " * patching code there corrupted camera data. Use verified 12-byte alignment\n"
        " * padding in .text just before the function at 0x639bf8a8 instead. */\n"
        "#define GAMMA_CAVE_VA   0x639bf89cu\n"
        "/* Inner gamma_apply target used by stub_coord/photo trampoline lives at 0x63c2328c */\n"
    )
    new_cave = (
        "/* 16-byte alignment gap in .text at 0x639c00d0: preceded by an unconditional\n"
        " * b.w at 0x639c00cc and followed by a function prologue at 0x639c00e0. */\n"
        "#define GAMMA_CAVE_VA   0x639c00d0u\n"
        "/* Inner gamma_apply target used by stub_coord/photo trampoline lives at 0x63c36194 */\n"
    )
    fl4 = replace_exact(fl4, old_cave, new_cave)

    fl4 = replace_exact(fl4,
        "/* Exact verified A7R4 v1.20 av-cam.bin original instruction bytes */\n"
        "static const unsigned char coord_orig[12] = {\n"
        "    0x29, 0xf5, 0x49, 0xf8, 0x28, 0x46, 0x21, 0x46, 0x00, 0xf0, 0x06, 0xf9\n"
        "};\n",
        "/* Exact verified A7R4A v1.11 av-cam.bin original instruction bytes */\n"
        "static const unsigned char coord_orig[12] = {\n"
        "    0x23, 0xf5, 0x06, 0xfa, 0x28, 0x46, 0x21, 0x46, 0x00, 0xf0, 0xbd, 0xfb\n"
        "};\n")
    fl4 = replace_exact(fl4,
        "static const uint32_t gamma_site_orig  = 0xb8caf610u; /* 10 f6 ca b8 = b.w 0x63c2328c */\n"
        "static const uint32_t gamma_site_patch = 0xb3d2f7acu; /* ac f7 d2 b3 = b.w 0x639bf89c */\n",
        "static const uint32_t gamma_site_orig  = 0xbaa2f60bu; /* 0b f6 a2 ba = b.w 0x63c36194 */\n"
        "static const uint32_t gamma_site_patch = 0xb240f795u; /* 95 f7 40 b2 = b.w 0x639c00d0 */\n")

    # ---- a7r4_fl4_stub.c: gamma_apply callee, coord wrapper callees, preview continuation ----
    stub = replace_exact(stub,
        "#define GAMMA_APPLY_R4  0x63c2328du\n",
        "#define GAMMA_APPLY_R4  0x63c36195u /* R4A v1.11 inner gamma_apply (Thumb) */\n")
    stub = replace_exact(stub,
        "/* R4 wrapper 0x63dd70e8 tail (after the 12 patched bytes at 0x63dd710e):\n"
        " *   mov r0,r5; mov r1,r4; bl 0x63dd7326; mov r0,r5; mov r1,r4;\n"
        " *   pop.w {r4,r5,r6,lr}; b.w 0x63b02680\n"
        " * Replaced block starts with bl 0x63b001a4 (matrix/coef callee). */\n",
        "/* R4A wrapper 0x63dedad6 tail (after the 12 patched bytes at 0x63dedafc):\n"
        " *   mov r0,r5; mov r1,r4; bl 0x63dee282; mov r0,r5; mov r1,r4;\n"
        " *   pop.w {r4,r5,r6,lr}; b.w 0x63b133e8\n"
        " * Replaced block starts with bl 0x63b10f0c (matrix/coef callee). */\n")
    stub = replace_exact(stub, '"ldr  r12, =0x63b001a5\\n"', '"ldr  r12, =0x63b10f0d\\n"')
    stub = replace_exact(stub, '"ldr  r12, =0x63dd7327\\n"', '"ldr  r12, =0x63dee283\\n"')
    stub = replace_exact(stub, '"ldr  r12, =0x63b02681\\n"', '"ldr  r12, =0x63b133e9\\n"')
    stub = replace_exact(stub,
        "/* R4 function 0x63e0689c: hook replaces 14 bytes at 0x63e068cc\n"
        " *   mov r1,r4; mov.w r2,#0x180; str.w r0,[r7,#0x424]; add.w r0,r7,#0x27c\n"
        " * followed by blx memcpy (0x63e068da) which preview_gamma_copy replaces.\n"
        " * Continue at 0x63e068de (after the memcpy). */\n",
        "/* R4A function 0x63e1d336: hook replaces 14 bytes at 0x63e1d36a\n"
        " *   mov r1,r4; mov.w r2,#0x180; str.w r0,[r7,#0x424]; add.w r0,r7,#0x27c\n"
        " * followed by blx memcpy (0x63e1d378) which preview_gamma_copy replaces.\n"
        " * Continue at 0x63e1d37c (after the memcpy). */\n")
    stub = replace_exact(stub, '"ldr r12, =0x63e068df\\n"', '"ldr r12, =0x63e1d37d\\n"')

    # verify no stale R4 hook literals remain in executable code (comments may mention history)
    import re as _re
    code_only = _re.sub(r"/\*.*?\*/", "", fl4 + "\n" + stub, flags=_re.S)
    code_only = _re.sub(r"//[^\n]*", "", code_only)
    for old in ("0x63dd710e", "0x63dda724", "0x63e068cc", "0x63e130f4", "0x639bf89c",
                "0x63c2328c", "0x63c2328d", "0x63b001a4", "0x63b001a5", "0x63dd7326",
                "0x63dd7327", "0x63b02680", "0x63b02681", "0x63e068df", "0xb8caf610",
                "0xb3d2f7ac", "10 f6 ca b8", "ac f7 d2 b3"):
        if old in code_only:
            raise RuntimeError(f"stale R4 literal remains after adaptation: {old}")

    write_new(src_dir / "a7r4_fl4.c", fl4.encode("utf-8"))
    write_new(src_dir / "a7r4_fl4_stub.c", stub.encode("utf-8"))
    for fn in ("a7r4_fl4_abi.h", "a7r4_fl4_data.h", "meta_fl4.S"):
        write_new(src_dir / fn, (UP / fn).read_bytes())
    return {"src_dir": str(src_dir)}


def run(cmd: list[str]) -> str:
    r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if r.returncode != 0:
        sys.stderr.write(r.stdout[-4000:] + "\n" + r.stderr[-8000:] + "\n")
        raise RuntimeError(f"command failed ({r.returncode}): {' '.join(cmd)}")
    return r.stdout


def null_exidx(ko: Path) -> int:
    raw = bytearray(ko.read_bytes())
    shoff = struct.unpack_from("<I", raw, 32)[0]
    shentsize = struct.unpack_from("<H", raw, 46)[0]
    shnum = struct.unpack_from("<H", raw, 48)[0]
    shstrndx = struct.unpack_from("<H", raw, 50)[0]
    stroff = struct.unpack_from("<I", raw, shoff + shstrndx * shentsize + 16)[0]
    targets = {".ARM.exidx", ".rel.ARM.exidx"}
    hit = 0
    for i in range(shnum):
        b = shoff + i * shentsize
        nm = struct.unpack_from("<I", raw, b)[0]
        end = raw.index(b"\0", stroff + nm)
        name = raw[stroff + nm:end].decode("latin1")
        if name in targets:
            struct.pack_into("<IIIIIIIIII", raw, b, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
            hit += 1
    ko.write_bytes(bytes(raw))
    return hit


def inspect_ko(ko: Path, src_dir: Path) -> dict:
    for p in (ANALYSIS / "a7v_fx2_lut_20261114" / "tools" / "deps", ANALYSIS / "python_deps"):
        if str(p) not in sys.path:
            sys.path.insert(0, str(p))
    from elftools.elf.elffile import ELFFile
    from elftools.elf.enums import ENUM_RELOC_TYPE_ARM
    arm_reloc_names = {v: k for k, v in ENUM_RELOC_TYPE_ARM.items()}

    raw = ko.read_bytes()
    f = ELFFile(__import__("io").BytesIO(raw))
    assert f.header["e_type"] == "ET_REL" and f.header["e_machine"] == "EM_ARM"
    assert f.elfclass == 32 and f.little_endian

    # allowed relocations and undefined symbols
    reloc_types = set()
    for sec in f.iter_sections():
        if sec.name.startswith(".rel"):
            for r in sec.iter_relocations():
                typ = r.entry["r_info_type"]
                name = arm_reloc_names.get(typ, str(typ))
                reloc_types.add(name)
    allowed_relocs = {"R_ARM_ABS32", "R_ARM_CALL", "R_ARM_JUMP24", "R_ARM_V4BX"}
    assert reloc_types <= allowed_relocs, f"unsupported relocs: {reloc_types - allowed_relocs}"

    symtab = f.get_section_by_name(".symtab")
    und = set()
    has_init = False
    for s in symtab.iter_symbols():
        if s["st_shndx"] == "SHN_UNDEF" and s.name:
            und.add(s.name)
        if s.name == "init_module" and s["st_info"]["bind"] == "STB_GLOBAL":
            has_init = True
    allowed_und = {"kallsyms_lookup_name", "printk", "stop_machine", "on_each_cpu"}
    assert und <= allowed_und, f"unexpected undefined symbols: {und - allowed_und}"
    assert has_init, "init_module missing"

    mod = f.get_section_by_name(".gnu.linkonce.this_module")
    assert mod is not None and mod["sh_size"] == 0x13C, f"this_module size {mod['sh_size'] if mod else None:#x}"
    mdata = mod.data()
    assert mdata[12:].split(b"\0", 1)[0] == b"a7r4_fl4h", "module name mismatch"
    mod_idx = f.get_section_index(".gnu.linkonce.this_module")
    mod_rel = None
    for sec in f.iter_sections():
        if sec.name.startswith(".rel") and sec.header.get("sh_info") == mod_idx:
            mod_rel = sec
            break
    assert mod_rel is not None, "missing relocation section for this_module"
    mod_relocs = {}
    for r in mod_rel.iter_relocations():
        s = symtab.get_symbol(r.entry["r_info_sym"])
        mod_relocs[r.entry["r_offset"]] = s.name
    assert mod_relocs.get(0xBC) == "init_module", f"init_module slot relocation mismatch: {mod_relocs}"
    assert 0x134 not in mod_relocs or mod_relocs[0x134] in ("", "0"), "unexpected cleanup relocation"
    modinfo = f.get_section_by_name(".modinfo").data()
    assert (VERMAGIC).encode() in modinfo, "vermagic mismatch"
    assert b"license=GPL" in modinfo and b"depends=" in modinfo

    # no relocations left for .ARM.exidx
    for sec in f.iter_sections():
        assert sec.name not in (".ARM.exidx", ".rel.ARM.exidx"), "exidx section remains"

    return {
        "bytes": len(raw), "sha256": sha(raw),
        "reloc_types": sorted(reloc_types),
        "undefined": sorted(und),
        "module_section_size": "0x13c",
        "module_name": "a7r4_fl4h",
        "init_module": True,
        "vermagic_present": True,
        "path": str(ko),
    }


def verify_firmware() -> dict:
    fw = AVCAM.read_bytes()
    out = {}
    for name, (va, hexs) in FINGERPRINTS.items():
        off = va - AVCAM_BASE
        got = fw[off:off + len(bytes.fromhex(hexs))].hex()
        assert got == hexs, f"{name} fingerprint mismatch at {va:#x}: got {got}, want {hexs}"
        out[name] = {"va": f"{va:#x}", "file_offset": f"{off:#x}", "bytes": hexs}
    # R4A gamma code structural checks around hook sites
    from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

    def dis_one(va, n=4):
        off = va - AVCAM_BASE
        return list(md.disasm(fw[off:off + n], va))

    # coord bytes must decode as bl matrix_callee; mov r0,r5; mov r1,r4; bl next_callee
    ins = dis_one(0x63DEDAFC, 12)
    assert len(ins) == 4 and ins[0].mnemonic == "bl" and ins[0].op_str == "#0x63b10f0c"
    assert ins[1].mnemonic + " " + ins[1].op_str == "mov r0, r5"
    assert ins[2].mnemonic + " " + ins[2].op_str == "mov r1, r4"
    assert ins[3].mnemonic == "bl" and ins[3].op_str == "#0x63dee282"
    # grid hook prologue
    ins = dis_one(0x63DF1654, 12)
    assert [i.mnemonic for i in ins[:4]] == ["push", "mov", "mov", "cbz"]
    # preview gamma 14 bytes
    ins = dis_one(0x63E1D36A, 14)
    assert ins[0].mnemonic + " " + ins[0].op_str == "mov r1, r4"
    assert ins[-1].mnemonic + " " + ins[-1].op_str == "add.w r0, r7, #0x27c"
    # gamma site b.w must target inner gamma_apply 0x63c36194
    ins = dis_one(0x63E2AC4C, 4)
    assert len(ins) == 1 and ins[0].mnemonic == "b.w" and ins[0].op_str == "#0x63c36194"
    # cave zeros sit between an unconditional b.w tail and a function prologue
    pre = dis_one(0x639C00CC, 4)
    assert len(pre) == 1 and pre[0].mnemonic == "b.w", "cave is not preceded by b.w"
    post = dis_one(0x639C00E0, 4)
    assert len(post) >= 2 and post[1].mnemonic == "push", "cave is not before a function"
    out["structure_checks"] = True
    out["avcam"] = {"path": str(AVCAM), "bytes": len(fw), "sha256": sha(fw), "base": f"{AVCAM_BASE:#x}"}
    return out


def make_blob_header(ko: Path, blob_path: Path, data: bytes):
    lines = []
    for i in range(0, len(data), 16):
        chunk = data[i:i + 16]
        lines.append("    " + ",".join(f"0x{b:02x}" for b in chunk) + ",")
    body = "\n".join(lines)
    text = (
        f"/* Auto-generated from {ko.name} ({len(data)} bytes). Do not edit. */\n"
        "#ifndef A7R4_FL4_KO_BLOB_H\n"
        "#define A7R4_FL4_KO_BLOB_H\n"
        f"#define A7R4_FL4_KO_SIZE {len(data)}u\n"
        f"static const unsigned char g_a7r4_fl4_ko[{len(data)}] = {{\n"
        f"{body}\n"
        "};\n"
        "#endif\n"
    )
    write_new(blob_path, text.encode("utf-8"))


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", type=Path, default=None)
    ap.add_argument("--skip-src", action="store_true")
    args = ap.parse_args()
    out = args.out or OUT
    if out.exists():
        raise SystemExit(f"refusing: output directory already exists: {out}")
    out.mkdir(parents=True)
    src_dir = out / "src"
    src_info = adapt_kmod_sources(src_dir)
    print("[*] adapted kmod sources ->", src_dir)

    if not ZIG.is_file():
        raise SystemExit(f"zig not found: {ZIG}")
    build_dir = out / "build"
    build_dir.mkdir()
    obj_dir = build_dir / "obj"
    obj_dir.mkdir()
    objs = []
    for src in ("a7r4_fl4.c", "a7r4_fl4_stub.c"):
        o = obj_dir / (Path(src).stem + ".o")
        run([str(ZIG), "cc", *CFLAGS_C, f"-I{src_dir}", "-c", str(src_dir / src), "-o", str(o)])
        objs.append(o)
    o_meta = obj_dir / "meta_fl4.o"
    run([str(ZIG), "cc", *CFLAGS_S, "-c", str(src_dir / "meta_fl4.S"), "-o", str(o_meta)])
    objs.append(o_meta)
    ko = build_dir / "a7r4_fl4.ko"
    run([str(ZIG), "ld.lld", "-r", "-o", str(ko), *[str(o) for o in objs]])
    n = null_exidx(ko)
    print("[*] nulled exidx section headers:", n)
    info = inspect_ko(ko, src_dir)
    fw_info = verify_firmware()
    data = ko.read_bytes()
    blob = out / "a7r4_fl4_ko_blob.h"
    make_blob_header(ko, blob, data)
    manifest = {
        "scope": "OFFLINE_STATIC_AND_CROSS_COMPILE_ONLY_NO_DEVICE_IO",
        "generated_by": str(Path(__file__).resolve()),
        "base": "A7R4A 1.11 av-cam.bin (base 0x635c6000)",
        "hooks": {k: f"{v:#x}" for k, v in HOOKS.items()},
        "source_adaption": src_info,
        "ko": info,
        "firmware": fw_info,
        "blob": {"path": str(blob), "bytes": blob.stat().st_size, "sha256": sha(blob.read_bytes())},
    }
    (out / "kmod_manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=1), encoding="utf-8")
    print(f"[+] built {ko} ({len(data)} B, sha256={info['sha256']})")
    print(f"[+] hook verification: PASS  blob: {blob} ({blob.stat().st_size} B)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
