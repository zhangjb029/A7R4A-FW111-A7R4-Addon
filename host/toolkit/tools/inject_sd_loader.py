#!/usr/bin/env python3
"""inject_sd_loader.py — 把 sd_loader_*.so 通过 USB Service Mode 注入 im.elf 的 RAM。

注入流程与 a7r3-toolkit 的 tools/deploy_ram.py 相同（远程 mmap → 写 dlopen stub →
cacheflush → 远程 dlopen），区别是：所有库名 / 偏移 / 型号都来自 profiles/*.json，
所以同一个脚本既能给 A7R3 参考自测，也能给填好偏移的 A7R4 用。

纯 RAM，不写 Flash。注入成功后看 /tmp_bt/sd_loader.log。

Usage:
    python tools/inject_sd_loader.py --profile profiles/a7r4a_v111.json
    python tools/inject_sd_loader.py --profile profiles/a7r4a_v111.json --loader build/sd_loader_a7r4_v120.so
    python tools/inject_sd_loader.py --profile profiles/a7r3_v310.json --loader build/sd_loader_a7r3_v310.so --allow-a7r3
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
import time
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

import camera_link as cl  # noqa: E402


def dig(d, path):
    cur = d
    for k in path:
        cur = cur[k]
    return cur


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--profile", type=Path, default=ROOT / "profiles" / "a7r4a_v111.json")
    ap.add_argument("--loader", type=Path, default=None, help="要注入的 .so（默认 build/sd_loader_<profile>.so）")
    ap.add_argument("--allow-a7r3", action="store_true")
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--opts", default="parse=1 trigger=1 syssnd=0 mode=3 preview=0 refresh=1 sdscan=1 calib=1 adf=1",
                    help="写给 addon 的 /tmp_bt/a7r4_opts 诊断开关")
    ap.add_argument("--capture", type=Path, default=None,
                    help="注入后把 USB 终端原始输出录到该文件（抓崩溃现场 / debuggerd 输出）")
    ap.add_argument("--capture-secs", type=float, default=14.0)
    args = ap.parse_args()

    profile_path = args.profile if args.profile.is_absolute() else (ROOT / args.profile)
    prof = json.loads(profile_path.read_text(encoding="utf-8"))
    model = str(prof.get("model", ""))
    if "7RM3" in model.upper() and not args.allow_a7r3:
        print("[!] 这是 A7R3 参考 profile；如确要用于 A7R3 自测请加 --allow-a7r3", file=sys.stderr)
        return 2
    if not prof.get("verified") and not args.force:
        print("[!] profile 还没 verified（A7R4 偏移未填完）。填好并把 verified 改 true，或 --force 强行试验",
              file=sys.stderr)
        return 2

    loader = args.loader or (ROOT / "build" / f"sd_loader_{profile_path.stem}.so")
    if not loader.is_absolute():
        loader = ROOT / loader
    so_bytes = cl.validate_arm32_shared_elf(loader)
    print(f"[*] loader = {loader.name} ({len(so_bytes)} bytes)")

    libc = dig(prof, ("host", "libc"))
    libdl = dig(prof, ("host", "libdl"))
    if not libc.get("map_suffix") or not libc.get("svc_off"):
        print("[!] profile 缺少 host.libc.map_suffix / svc_off", file=sys.stderr)
        return 2
    if not libdl.get("map_suffix") or not libdl.get("dlopen_off") or not libdl.get("dlerror_off"):
        print("[!] profile 缺少 host.libdl.* 字段", file=sys.stderr)
        return 2

    libc_offset = int(libc["svc_off"], 0)
    dlopen_offset = int(libdl["dlopen_off"], 0)
    dlerror_offset = int(libdl["dlerror_off"], 0)

    driver_ctx = None
    try:
        driver_ctx, dev, backend, sh, cam_model = cl.open_service_session(
            model_match=prof.get("model_match") or None, force=args.force
        )

        sh("echo -n 'keepalive' > /sys/power/wake_lock 2>/dev/null || true")
        cl.check_tmpbt_space(sh, len(so_bytes) + 4096)

        pid = cl.get_verified_im_pid(sh, force=args.force)
        maps = sh(f"cat /proc/{pid}/maps", timeout=20)

        if libc["map_suffix"] not in maps or libdl["map_suffix"] not in maps:
            raise RuntimeError(
                f"im.elf (PID={pid}) 的 maps 里找不到 {libc['map_suffix']} 或 {libdl['map_suffix']}："
                "profile 里的 map_suffix 与这台机身的实际库名不符"
            )
        libc_base = cl.parse_map_rx_base(maps, libc["map_suffix"])
        libdl_base = cl.parse_map_rx_base(maps, libdl["map_suffix"])
        if not libc_base or not libdl_base:
            raise RuntimeError("maps 里没找到 libc / libdl 的 r-xp 映射")
        print(f"[*] libc r-xp base = {libc_base:#010x}, libdl r-xp base = {libdl_base:#010x}")

        missing = [s for s in prof.get("host", {}).get("required_libs", []) if s not in maps]
        if missing and not args.force:
            raise RuntimeError(f"im.elf 缺少 profile 要求的映射库: {missing}")

        reader = "/tmp_bt/sdk_show_hex"
        writer = "/tmp_bt/sdk_mem_writer"
        cl.upload_tmpbt(backend, sh, reader,
                        cl.build_show_hex_elf(source_path=f"/proc/{pid}/mem", max_bytes=256), executable=True)
        cl.upload_tmpbt(backend, sh, writer, cl.build_mem_writer_elf(pid=pid), executable=True)
        svc_addr = libc_base + libc_offset

        # 选一个没被映射过的 /tmp_bt 名字（dlopen 同名字不会重新执行构造函数）
        target_so = None
        for idx in range(1, 32):
            cand = "/tmp_bt/sd_loader_ram.so" if idx == 1 else f"/tmp_bt/sd_loader_ram_{idx}.so"
            if cand not in maps:
                target_so = cand
                break
        if target_so is None:
            raise RuntimeError("本轮开机热加载槽位已耗尽，请重启相机后再注入")

        sh(": > /tmp_bt/sd_loader.log")
        sh(": > /tmp_bt/a7r4_addon.log 2>/dev/null; true")
        opts = "".join(ch for ch in str(args.opts) if ch.isalnum() or ch in " =_.")
        sh(f"echo '{opts}' > /tmp_bt/a7r4_opts")
        print(f"[*] addon opts: {opts}")
        cl.upload_tmpbt(backend, sh, target_so, so_bytes, executable=True)

        mmap_elf = cl.build_remote_svc_elf(pid, svc_addr, 192, (0, 0x10000, 7, 0x22, 0xFFFFFFFF, 0))
        cl.upload_tmpbt(backend, sh, "/tmp_bt/sdk_mmap", mmap_elf, executable=True)
        alloc_base = cl.parse_syscall_result(sh("/tmp_bt/sdk_mmap; echo SVC_RC_$?"))
        if alloc_base == 0 or (alloc_base & 0xFFF) != 0 or alloc_base >= 0xBF000000:
            raise RuntimeError(f"远程 mmap2 返回异常地址: {alloc_base:#010x}")
        print(f"[*] remote mmap stub page @ {alloc_base:#010x}")

        try:
            stub_blob, _, res_addr, trap_addr = cl.build_dlopen_stub_bytes(
                alloc_base, libdl_base + dlopen_offset, libdl_base + dlerror_offset, target_so
            )
            cl.upload_tmpbt(backend, sh, "/tmp_bt/sdk_stub.bin", stub_blob)
            if "WR_0" not in sh(f"{writer} 0x{alloc_base:x} /tmp_bt/sdk_stub.bin; echo WR_$?"):
                raise RuntimeError("mem_writer failed")
            cflush_elf = cl.build_remote_svc_elf(pid, svc_addr, 0xF0002, (alloc_base, alloc_base + 0x1000, 0))
            cl.upload_tmpbt(backend, sh, "/tmp_bt/sdk_cflush", cflush_elf, executable=True)
            cl.parse_syscall_result(sh("/tmp_bt/sdk_cflush; echo SVC_RC_$?"))

            dl_elf = cl.build_remote_dlopen_elf(pid, alloc_base, alloc_base + 0xF800, trap_addr)
            cl.upload_tmpbt(backend, sh, "/tmp_bt/sdk_dlopen", dl_elf, executable=True)
            dl_out = sh("/tmp_bt/sdk_dlopen; echo DL_RC_$?", timeout=25)
            if "DL_RC_0" not in dl_out:
                raise RuntimeError(f"remote dlopen failed: {dl_out!r}")
            handle, _ = struct.unpack("<II", cl.read_mem_bytes(sh, reader, res_addr, 8))
            print(f"[+] dlopen({target_so}) -> handle={handle:#08x}")
            if handle == 0:
                raise RuntimeError("dlopen returned NULL")
        finally:
            try:
                munmap_elf = cl.build_remote_svc_elf(pid, svc_addr, 91, (alloc_base, 0x10000))
                cl.upload_tmpbt(backend, sh, "/tmp_bt/sdk_munmap", munmap_elf, executable=True)
                cl.parse_syscall_result(sh("/tmp_bt/sdk_munmap; echo SVC_RC_$?"))
            except Exception as exc:  # noqa: BLE001
                print(f"[!] 清理远程临时页时警告 (可忽略): {exc}", file=sys.stderr)

        if args.capture:
            print("[*] ---- early /tmp_bt/a7r4_addon.log ----")
            try:
                print(sh("/bin/busybox cat /tmp_bt/a7r4_addon.log 2>/dev/null || echo '(no addon log)'",
                         timeout=3))
            except Exception as exc:  # noqa: BLE001
                print(f"[!] early log read failed: {exc}")
            print(f"[*] 开始录制终端原始输出 {args.capture_secs:.0f}s -> {args.capture}")
            end = time.monotonic() + args.capture_secs
            total = 0
            cap = args.capture
            cap.parent.mkdir(parents=True, exist_ok=True)
            with open(cap, "wb") as f:
                f.write("\n===== capture start =====\n".encode())
                while time.monotonic() < end:
                    try:
                        chunk = dev.readTerminal()
                    except Exception as exc:  # noqa: BLE001
                        f.write(f"\n[!] readTerminal error: {exc}\n".encode())
                        break
                    if chunk:
                        f.write(chunk)
                        f.flush()
                        total += len(chunk)
                    else:
                        time.sleep(0.02)
            print(f"[*] 录制结束: {total} 字节 -> {cap}")
            try:
                print("[*] ---- after /tmp_bt/a7r4_addon.log ----")
                print(sh("/bin/busybox cat /tmp_bt/a7r4_addon.log 2>/dev/null || echo '(no addon log)'",
                         timeout=5))
            except Exception as exc:  # noqa: BLE001
                print(f"[!] 相机已重启/失联（很可能就是崩溃）: {exc}")
            return 0

        time.sleep(0.8)
        print("[*] ---- /tmp_bt/sd_loader.log ----")
        print(sh("/bin/busybox cat /tmp_bt/sd_loader.log 2>/dev/null || echo '(no log)'"))
        print("[*] ---- /tmp_bt/stage.log / sd_probe.log ----")
        print(sh("/bin/busybox cat /tmp_bt/stage.log 2>/dev/null; "
                 "/bin/busybox cat /tmp_bt/sd_probe.log 2>/dev/null; true"))
        time.sleep(0.6)
        print("[*] ---- /tmp_bt/a7r4_addon.log ----")
        print(sh("/bin/busybox cat /tmp_bt/a7r4_addon.log 2>/dev/null || echo '(no addon log)'"))
        return 0
    finally:
        if driver_ctx is not None:
            driver_ctx.__exit__(None, None, None)


if __name__ == "__main__":
    raise SystemExit(main())