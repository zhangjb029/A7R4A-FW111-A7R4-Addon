#!/usr/bin/env python3
"""remote_key_probe.py — 通过相机自带 /usr/bin/sndcmd.elf 往 OSAL 队列 0x007A018C
发「远程键」同步消息（A7R4 v1.20 移植自 gitchw/A7R4A-Extra-Menu 的 remote-shoot 思路）。

A7R4 v1.20 libObj 键码表（VA 0x14248c0 附近）：
  0x1a00000d KEY_REMOTE_MOV_REC
  0x1a00000e KEY_REMOTE_S1
  0x1a00000f KEY_REMOTE_S2
  0x1a000025 KEY_REMOTE_RIGHT
  0x1a000026 KEY_REMOTE_FOCUS_DRIVE_NEAR_FAR
  0x1a000027 KEY_REMOTE_AF_MF_CHANGE
  0x1a000030 KEY_REMOTE_STEP_FOCUS_NEAR
  0x1a000031 KEY_REMOTE_STEP_FOCUS_FAR
（A7R4A 1.12 上 gitchw 用的是 S1=0x1a00000d / S2=0x1a00000e / FOCUS_DRIVE=0x1a000025，版本间整体偏移 1）

用法（Mac，由 a7r4.sh 负责提权）：
  ./a7r4.sh remote check                 # 只看 sndcmd 是否存在 + 版本 + 目录
  ./a7r4.sh remote raw <key> <press> [ex]
  ./a7r4.sh remote shot                  # S1→S2→松开 拍一张
  ./a7r4.sh remote press <key> [ex] [hold_ms]
  ./a7r4.sh remote bracket <count> <key> <ex> [settle_ms]
"""
from __future__ import annotations

import argparse
import sys
import time
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))
import camera_link as cl  # noqa: E402

SNDCMD = "/usr/bin/sndcmd.elf"
QID = "0x007A018C"

KEY_S1 = 0x1A00000E
KEY_S2 = 0x1A00000F
KEY_FOCUS_DRIVE = 0x1A000026
KEY_STEP_NEAR = 0x1A000030
KEY_STEP_FAR = 0x1A000031
KEY_AFMF = 0x1A000027


class Cam:
    def __init__(self):
        self.ctx, self.dev, self.backend, self.sh, self.model = cl.open_service_session(force=True)

    def run(self, cmd: str, timeout: float = 10.0) -> str:
        return self.sh(cmd, timeout=timeout)

    def snd(self, key: int, press: int, ex: int = 0) -> str:
        cmd = (
            f"{SNDCMD} --sync {QID} d:2 d:0x{key:08X} d:0 d:{1 if press else 0} d:0x{ex:x} "
            f"2>&1; echo __RC__=$?"
        )
        out = self.run(cmd)
        print(f"  snd key=0x{key:08X} press={press} ex=0x{ex:x} -> {out.strip()!r}")
        return out

    def shot(self, s1_hold_ms=120, s2_hold_ms=200):
        self.snd(KEY_S1, 1, 0)
        time.sleep(s1_hold_ms / 1000.0)
        self.snd(KEY_S2, 1, 0)
        time.sleep(s2_hold_ms / 1000.0)
        self.snd(KEY_S2, 0, 0)
        self.snd(KEY_S1, 0, 0)


def photo_listing(cam: "Cam") -> str:
    """尽量在相机 shell 里找 DCIM 并列出内容（只用 busybox，shell 里没有 head）。"""
    cmd = (
        "/bin/busybox find / -maxdepth 4 -type d -name DCIM 2>/dev/null | "
        "while read d; do echo \"== $d\"; /bin/busybox ls -lt $d/*/ 2>/dev/null; done"
    )
    try:
        out = cam.run(cmd, timeout=12)
        lines = out.splitlines()
        return "\n".join(lines[:25]) + ("\n...(truncated)" if len(lines) > 25 else "")
    except Exception as exc:  # noqa: BLE001
        return f"(listing failed: {exc})"


def main() -> int:
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="mode", required=True)
    sub.add_parser("check")
    sub.add_parser("smoke")
    pm = sub.add_parser("menu")
    pm.add_argument("key", nargs="?", default="1AB")
    p = sub.add_parser("raw")
    p.add_argument("key")
    p.add_argument("press", type=int)
    p.add_argument("ex", nargs="?", default="0")
    p = sub.add_parser("shot")
    p.add_argument("--s1-hold", type=int, default=120)
    p.add_argument("--s2-hold", type=int, default=200)
    p = sub.add_parser("press")
    p.add_argument("key")
    p.add_argument("ex", nargs="?", default="0")
    p.add_argument("hold", nargs="?", type=int, default=40)
    p = sub.add_parser("bracket")
    p.add_argument("count", type=int)
    p.add_argument("key")
    p.add_argument("ex")
    p.add_argument("settle", nargs="?", type=int, default=400)
    args = ap.parse_args()

    cam = Cam()
    print(f"[*] camera session OK model={cam.model!r}")

    if args.mode == "check":
        print(cam.run(
            "ls -l /usr/bin/sndcmd.elf 2>&1; "
            f"{SNDCMD} --ver 2>&1; echo __RC__=$?; "
            "echo ---; ls / 2>&1; echo ---; ls -d /media/* /mnt/* /DCIM /PRIVATE 2>/dev/null"
        ))
        return 0

    if args.mode == "smoke":
        print(cam.run(
            "ls -l /usr/bin/sndcmd.elf 2>&1; "
            f"{SNDCMD} --ver 2>&1; echo __RC__=$?"
        ))
        print("[*] photos BEFORE:")
        print(photo_listing(cam))
        print("[*] sending S1/S2 via sndcmd -> queue 0x007A018C ...")
        cam.shot()
        time.sleep(1.5)
        print("[*] photos AFTER:")
        print(photo_listing(cam))
        return 0

    if args.mode == "menu":
        # 控制变量：用同一路径（sndcmd -> 0x7A018C -> 0x7A0020）点一个已知有效的实体键
        k = int(args.key, 16)
        print(f"[*] click physical key 0x{k:X} via sndcmd (默认 0x1AB=MENU) ...")
        cam.snd(k, 1, 0)
        time.sleep(0.12)
        cam.snd(k, 0, 0)
        print("[*] 看相机屏幕：菜单打开了吗？")
        return 0

    if args.mode == "raw":
        cam.snd(int(args.key, 16), args.press, int(args.ex, 16))
        return 0

    if args.mode == "shot":
        cam.shot(args.s1_hold, args.s2_hold)
        return 0

    if args.mode == "press":
        k = int(args.key, 16)
        ex = int(args.ex, 16)
        cam.snd(k, 1, ex)
        time.sleep(args.hold / 1000.0)
        cam.snd(k, 0, 0)
        return 0

    if args.mode == "bracket":
        k = int(args.key, 16)
        ex = int(args.ex, 16)
        for i in range(args.count):
            print(f"[shot {i+1}/{args.count}]")
            cam.shot()
            if i + 1 < args.count:
                time.sleep(0.3)
                cam.snd(k, 1, ex)
                time.sleep(0.04)
                cam.snd(k, 0, 0)
                time.sleep(args.settle / 1000.0)
        return 0
    return 2


if __name__ == "__main__":
    raise SystemExit(main())