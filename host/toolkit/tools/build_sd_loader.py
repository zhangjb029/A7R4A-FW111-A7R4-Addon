#!/usr/bin/env python3
"""Cross-compile src/sd_loader/sd_loader.c into a freestanding ARMv7-A .so for the camera.

It generates build/generated/<profile>/sd_profile.h from the profile JSON first, then compiles
with either a local LLVM (clang + ld.lld, set A7R4_CC or have clang in PATH) or the pip-installable
`ziglang` package (python3 -m ziglang cc) as a fallback. After linking it validates the product:

  * ELF32 little-endian ARM, ET_DYN
  * no DT_RELCOUNT  (breaks the camera's old glibc 2.11.2 ld.so with BIND_NOW)
  * undefined symbols: only weak pthread_create is allowed

Usage:
    python tools/build_sd_loader.py --profile profiles/a7r4a_v111.json
    python tools/build_sd_loader.py --profile profiles/a7r3_v310.json --allow-a7r3   # self-test only
"""
from __future__ import annotations

import argparse
import io
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
SRC = ROOT / "src" / "sd_loader" / "sd_loader.c"

try:
    from elftools.elf.elffile import ELFFile
    from elftools.elf.dynamic import DynamicSection
except ImportError:  # pragma: no cover
    ELFFile = None


def run(cmd: list[str], **kw) -> subprocess.CompletedProcess:
    print("[*] " + " ".join(str(c) for c in cmd))
    return subprocess.run(cmd, text=True, **kw)


def find_compiler() -> tuple[list[str], bool]:
    """return (compiler_cmd_prefix, needs_explicit_lld_driver)"""
    env = os.environ.get("A7R4_CC", "").strip()
    if env:
        return env.split(), True
    clang = shutil.which("clang")
    lld = shutil.which("ld.lld")
    if clang and lld:
        return [clang, f"-fuse-ld={lld}"], False
    try:
        import ziglang  # noqa: F401
        return [sys.executable, "-m", "ziglang", "cc"], False
    except ImportError:
        pass
    return [], False


def strip_relcount_from_dynamic(path: Path) -> bool:
    """zig's bundled lld refuses `-z nocombreloc` and still emits DT_RELCOUNT.
    The camera's glibc 2.11.2 ld.so crashes on DT_RELCOUNT + BIND_NOW, so we remove
    the DT_RELCOUNT / DT_RELACOUNT entries from .dynamic by compacting the table
    (padding the tail with DT_NULL). Returns True if something was removed."""
    raw = path.read_bytes()
    elf = ELFFile(io.BytesIO(raw))
    dyn = None
    for sec in elf.iter_sections():
        if sec.name == ".dynamic":
            dyn = sec
            break
    if dyn is None:
        return False
    off = dyn["sh_offset"]
    n = dyn["sh_size"] // 8
    entries = [raw[off + 8 * i: off + 8 * i + 8] for i in range(n)]
    tags = [struct.unpack("<i", e[:4])[0] for e in entries]
    DT_RELCOUNT, DT_RELACOUNT = 0x6FFFFFFA, 0x6FFFFFF9
    if DT_RELCOUNT not in tags and DT_RELACOUNT not in tags:
        return False
    kept = [e for t, e in zip(tags, entries) if t not in (DT_RELCOUNT, DT_RELACOUNT)]
    while len(kept) < n:
        kept.append(b"\x00" * 8)
    blob = raw[:off] + b"".join(kept) + raw[off + 8 * n:]
    path.write_bytes(blob)
    return True


def validate_so(path: Path) -> list[str]:
    errs: list[str] = []
    if ELFFile is None:
        print("[!] pyelftools 未安装，跳过产物校验", file=sys.stderr)
        return errs
    with open(path, "rb") as fp:
        elf = ELFFile(fp)
        if elf.elfclass != 32 or not elf.little_endian or elf.header["e_machine"] not in (40, "EM_ARM"):
            errs.append("not ARM32 little-endian ELF")
        if elf.header["e_type"] != "ET_DYN":
            errs.append(f"e_type is {elf.header['e_type']}, expected ET_DYN")
        # DT_RELCOUNT / DT_RELACOUNT
        for sec in elf.iter_sections():
            if isinstance(sec, DynamicSection):
                for tag in sec.iter_tags():
                    if tag.entry.d_tag in ("DT_RELCOUNT", "DT_RELACOUNT"):
                        errs.append(f"{tag.entry.d_tag} emitted (breaks old ld.so BIND_NOW)")
        # undefined symbols
        dynsym = elf.get_section_by_name(".dynsym")
        if dynsym is not None:
            for sym in dynsym.iter_symbols():
                if sym["st_shndx"] == "SHN_UNDEF" and sym.name:
                    bind = sym["st_info"]["bind"]
                    print(f"    UND {bind:<6} {sym.name}")
                    if not (bind == "STB_WEAK" and sym.name == "pthread_create"):
                        errs.append(f"unexpected undefined symbol: {bind} {sym.name}")
    return errs


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--profile", type=Path, default=ROOT / "profiles" / "a7r4a_v111.json")
    ap.add_argument("--out", type=Path, default=None)
    ap.add_argument("--src", type=Path, default=None, help="C 源文件（默认 src/sd_loader/sd_loader.c）")
    ap.add_argument("--allow-a7r3", action="store_true", help="允许用 A7R3 参考 profile 自测编译")
    ap.add_argument("--header-dir", type=Path, default=None,
                    help="生成 sd_profile.h 的目录（默认 build/generated/<profile>）")
    ap.add_argument("--stage", type=int, default=None,
                    help="分级调试：1/2/3/4（默认不设=99 完整加载器）")
    args = ap.parse_args()

    profile = args.profile if args.profile.is_absolute() else (ROOT / args.profile)
    if not profile.is_file():
        print(f"[!] profile 不存在: {profile}", file=sys.stderr)
        return 2
    prof_name = profile.stem
    src = args.src or SRC
    if not src.is_absolute():
        src = ROOT / src
    out_name = f"sd_loader_{prof_name}.so" if src == SRC else f"{src.stem}_{prof_name}.so"
    if args.stage is not None and src == SRC:
        out_name = f"sd_loader_{prof_name}_s{args.stage}.so"
    out = args.out or (ROOT / "build" / out_name)
    hdr_dir = args.header_dir or (ROOT / "build" / "generated" / prof_name)
    hdr_dir.mkdir(parents=True, exist_ok=True)
    header = hdr_dir / "sd_profile.h"

    gen = [sys.executable, str(TOOLS / "gen_profile_header.py"), "--profile", str(profile), "--out", str(header)]
    if args.allow_a7r3:
        gen.append("--allow-a7r3")
    if subprocess.run(gen).returncode != 0:
        return 2

    cc, explicit_lld = find_compiler()
    if not cc:
        print("[!] 找不到编译器：安装 LLVM (clang+ld.lld) 或 `pip install ziglang`，或设置 A7R4_CC", file=sys.stderr)
        return 2

    is_zig = "ziglang" in " ".join(cc)
    cmd = [
        *cc,
        "--target=arm-linux-gnueabi",
        *([] if is_zig else ["-march=armv7-a", "-mfloat-abi=soft"]),
        "-shared",
        "-fPIC",
        "-O2",
        "-nostdlib",
        "-ffreestanding",
        "-fno-builtin",
        "-fno-exceptions",
        "-fno-unwind-tables",
        "-fno-asynchronous-unwind-tables",
        "-fvisibility=hidden",
        f"-I{hdr_dir}",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-Wno-unused-parameter",
        *([f"-DSD_STAGE={args.stage}"] if args.stage is not None else []),
        "-Wl,-z,now",
        *([] if is_zig else ["-Wl,-z,nocombreloc"]),  # zig's lld wrapper rejects -z nocombreloc
        "-o",
        str(out),
        str(src),
    ]
    res = run(cmd)
    if res.returncode != 0:
        return res.returncode
    print(f"[+] Built {out} ({out.stat().st_size} bytes)")
    if ELFFile is not None:
        errs_pre = validate_so(out)
        if any("DT_RELCOUNT" in e for e in errs_pre):
            if strip_relcount_from_dynamic(out):
                print("[*] Patched out DT_RELCOUNT from .dynamic (post-link fix for old ld.so)")
    errs = validate_so(out)
    if errs:
        for e in errs:
            print(f"[!] {e}", file=sys.stderr)
        return 3
    print("[+] ELF validation passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())