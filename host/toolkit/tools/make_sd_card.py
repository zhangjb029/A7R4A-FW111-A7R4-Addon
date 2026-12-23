#!/usr/bin/env python3
"""make_sd_card.py — 在 SD 卡（或任意目录）里生成 sd_loader 约定的 A7R4_SD/ 目录。

生成内容（与 src/sd_loader/sd_loader.c 的解析规则一致）：
    <out>/A7R4_SD/addon.so        载荷（移植好的扩展菜单 .so，ELF32 ARM ET_DYN）
    <out>/A7R4_SD/manifest.txt    addon.so <十进制字节数> <8位小写十六进制 FNV-1a-32>

Usage:
    python tools/make_sd_card.py --out /Volumes/SONY --payload build/addon_a7r4.so
    python tools/make_sd_card.py --out /Volumes/SONY --verify
"""
from __future__ import annotations

import argparse
import shutil
import struct
import sys
from pathlib import Path

SD_DIR_DEFAULT = "A7R4_SD"
MAX_PAYLOAD_DEFAULT = 786432  # 与 profile 的 sd_loader.max_payload 一致


def fnv1a32(data: bytes) -> int:
    h = 2166136261
    for b in data:
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return h


def check_arm32_so(data: bytes) -> None:
    if len(data) < 52 or data[:4] != b"\x7fELF":
        raise ValueError("载荷不是 ELF 文件")
    if data[4] != 1 or data[5] != 1:
        raise ValueError("载荷不是 ELF32 小端")
    e_type, e_machine = struct.unpack_from("<HH", data, 16)
    if e_type != 3:
        raise ValueError(f"载荷不是 ET_DYN 共享库 (e_type={e_type})")
    if e_machine != 40:
        raise ValueError(f"载荷不是 ARM (e_machine={e_machine})，目标设备要求 ARM32")


def do_make(out: Path, payload: Path, sd_dir: str, max_payload: int) -> int:
    data = payload.read_bytes()
    try:
        check_arm32_so(data)
    except ValueError as exc:
        print(f"[!] {exc}: {payload}", file=sys.stderr)
        return 2
    if len(data) > max_payload:
        print(f"[!] 载荷 {len(data)} 字节超过上限 {max_payload}，需要同步调大 profile 的 max_payload "
              "并重新编译 sd_loader", file=sys.stderr)
        return 2
    target_dir = out / sd_dir
    target_dir.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(payload, target_dir / "addon.so")
    digest = fnv1a32(data)
    manifest = (
        "# a7r4-sd-port manifest (tools/make_sd_card.py)\n"
        "# <file> <size-bytes> <fnv1a32-hex>\n"
        f"addon.so {len(data)} {digest:08x}\n"
    )
    (target_dir / "manifest.txt").write_text(manifest, encoding="ascii")
    print(f"[+] 写入 {target_dir / 'addon.so'} ({len(data)} bytes)")
    print(f"[+] 写入 {target_dir / 'manifest.txt'}  size={len(data)} fnv1a32={digest:08x}")
    print("[*] 把整个目录放到 SD 卡根目录（FAT32/exFAT 均可），然后注入 sd_loader：")
    print("    python tools/inject_sd_loader.py --profile profiles/a7r4a_v111.json")
    return 0


def do_verify(out: Path, sd_dir: str) -> int:
    target_dir = out / sd_dir
    payload = target_dir / "addon.so"
    manifest = target_dir / "manifest.txt"
    if not payload.is_file() or not manifest.is_file():
        print(f"[!] {target_dir} 里缺少 addon.so 或 manifest.txt", file=sys.stderr)
        return 2
    data = payload.read_bytes()
    want_size = want_fnv = None
    for line in manifest.read_text(encoding="ascii", errors="replace").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) >= 3 and parts[0].lower() == "addon.so":
            want_size = int(parts[1])
            want_fnv = int(parts[2], 16)
    if want_size is None:
        print("[!] manifest 里没有 addon.so 行", file=sys.stderr)
        return 2
    got_fnv = fnv1a32(data)
    ok = (len(data) == want_size and got_fnv == want_fnv)
    print(f"[*] size: file={len(data)} manifest={want_size}")
    print(f"[*] fnv1a32: file={got_fnv:08x} manifest={want_fnv:08x}")
    print("[+] OK" if ok else "[!] 校验失败")
    return 0 if ok else 1


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", type=Path, required=True, help="SD 卡根目录（或任意目标目录）")
    ap.add_argument("--payload", type=Path, default=None, help="载荷 .so（移植好的 addon）")
    ap.add_argument("--sd-dir", default=SD_DIR_DEFAULT, help="SD 卡上的目录名（默认 A7R4_SD）")
    ap.add_argument("--max-payload", type=int, default=MAX_PAYLOAD_DEFAULT)
    ap.add_argument("--verify", action="store_true", help="只校验目录里已有的文件")
    args = ap.parse_args()
    if args.verify:
        return do_verify(args.out, args.sd_dir)
    if args.payload is None:
        ap.error("需要 --payload（或用 --verify 校验已有目录）")
    return do_make(args.out, args.payload, args.sd_dir, args.max_payload)


if __name__ == "__main__":
    raise SystemExit(main())