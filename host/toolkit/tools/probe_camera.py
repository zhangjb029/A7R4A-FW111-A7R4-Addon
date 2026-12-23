#!/usr/bin/env python3
"""probe_camera.py — 只读探测 USB Service Mode 下的相机，并把它运行的 /lib 抓到本地。

用于 A7R4 移植的第一步（P0）：
  * 打印机身型号、内核/固件信息
  * 取 im.elf 的 /proc/<pid>/maps、/proc/cpuinfo、/lib 目录列表
  * 把 im.elf 实际映射的 .so 用 Senser readFile 只读下载（MD5 校验）到 firmware/a7r4/lib/

Usage:
    python tools/probe_camera.py
    python tools/probe_camera.py --model-match ILCE-7RM4A --key-only
    python tools/probe_camera.py --force            # 跳过型号校验
"""
from __future__ import annotations

import argparse
import io
import json
import re
import sys
import time
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

import camera_link as cl  # noqa: E402

# 移植核心库（--key-only 时只抓这些，其余靠 --all 或后续再抓）
KEY_LIB_HINTS = (
    "libc-", "libc.so", "libdl-", "libdl.so", "libpthread-", "libpthread.so", "libm-", "libm.so",
    "libObj.so", "viewUnified", "libBizFw.so", "libInfraFsys.so", "libInfraMediaCommon.so",
    "libmpr.so", "libSys.so", "libView.so", "libcom.so", "libDisp",
)


def extract_mapped_libs(maps_text: str) -> list[str]:
    libs: list[str] = []
    seen: set[str] = set()
    for line in maps_text.splitlines():
        parts = line.split()
        if len(parts) < 6:
            continue
        path = parts[5].strip()
        if not path.startswith("/"):
            continue
        if ".so" not in path:
            continue
        if path in seen:
            continue
        seen.add(path)
        libs.append(path)
    return libs


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", type=Path, default=ROOT / "firmware" / "a7r4a")
    ap.add_argument("--model-match", default="ILCE-7RM4A", help="机身型号需包含的串（空串=不校验）")
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--key-only", action="store_true", help="只下载 KEY_LIB_HINTS 命中的库")
    ap.add_argument("--no-download", action="store_true", help="只探测与保存 maps/列表，不下载 .so")
    args = ap.parse_args()

    out: Path = args.out
    lib_dir = out / "lib"
    lib_dir.mkdir(parents=True, exist_ok=True)

    driver_ctx, dev, backend, sh, model = None, None, None, None, ""
    try:
        driver_ctx, dev, backend, sh, model = cl.open_service_session(
            model_match=args.model_match or None, force=args.force
        )

        info = {
            "model": model,
            "probed_at": time.strftime("%Y-%m-%d %H:%M:%S"),
        }
        for key, cmd in (
            ("uname", "uname -a"),
            ("proc_version", "/bin/busybox cat /proc/version 2>/dev/null || true"),
            ("cpuinfo", "/bin/busybox head -n 40 /proc/cpuinfo 2>/dev/null || true"),
            ("lib_listing", "/bin/busybox ls -l /lib 2>/dev/null || true"),
        ):
            try:
                info[key] = sh(cmd).strip()
            except Exception as exc:  # noqa: BLE001
                info[key] = f"(error: {exc})"
        (out / "device_info.json").write_text(json.dumps(info, ensure_ascii=False, indent=2) + "\n",
                                              encoding="utf-8")
        print(f"[*] uname: {info.get('uname')}")
        print(f"[*] /proc/version: {info.get('proc_version')}")

        pid = cl.get_verified_im_pid(sh, force=args.force)
        print(f"[*] im.elf PID = {pid}")
        maps_text = sh(f"cat /proc/{pid}/maps", timeout=20)
        (out / "maps.txt").write_text(maps_text, encoding="utf-8")
        libs = extract_mapped_libs(maps_text)
        print(f"[*] im.elf 映射了 {len(libs)} 个 .so")
        for p in libs:
            print(f"    {p}")

        chosen: list[str] = []
        if not args.no_download:
            for p in libs:
                if args.key_only:
                    base = p.rsplit("/", 1)[-1]
                    if not any(h.lower() in base.lower() for h in KEY_LIB_HINTS):
                        continue
                # 只抓真实文件系统里的库，跳过 /tmp_bt 下自己注入过的
                if p.startswith("/tmp_bt/"):
                    continue
                chosen.append(p)

            results = []
            for p in chosen:
                base = p.rsplit("/", 1)[-1]
                dst = lib_dir / base
                try:
                    data = cl.read_camera_file_verified(backend, sh, p)
                    dst.write_bytes(data)
                    print(f"[+] {p} -> {dst.relative_to(ROOT)} ({len(data)} bytes)")
                    results.append({"remote": p, "saved_as": str(dst.relative_to(out)),
                                    "size": len(data), "md5": __import__("hashlib").md5(data).hexdigest()})
                except Exception as exc:  # noqa: BLE001
                    print(f"[!] 下载 {p} 失败: {exc}")
                    results.append({"remote": p, "error": str(exc)})
            info["downloaded"] = results
            (out / "device_info.json").write_text(json.dumps(info, ensure_ascii=False, indent=2) + "\n",
                                                  encoding="utf-8")

        print("")
        print("[+] 探测完成。下一步：")
        print(f"    python tools/analyze_libs.py --libs {out.relative_to(ROOT)}/lib "
              f"--maps {out.relative_to(ROOT)}/maps.txt --profile profiles/a7r4a_v111.json")
        return 0
    finally:
        if driver_ctx is not None:
            driver_ctx.__exit__(None, None, None)


if __name__ == "__main__":
    raise SystemExit(main())