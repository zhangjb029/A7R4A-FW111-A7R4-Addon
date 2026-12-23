#!/usr/bin/env python3
"""quick_push.py — 一次命令把人新的 addon.so 推到相机并加载（免 SD 卡 / 免拔电池）。

流程：
  1) （可选）如果本机已有旧 addon 在跑：写 /tmp_bt/addon_quit 让旧实例自卸并还原 hook
  2) 直接用 USB Service Mode 把新的 addon.so 上传到 /tmp_bt/sdl_loader_ram_<k>.so 并 dlopen
     （复用 inject_sd_loader.py 的远程 dlopen 逻辑，--loader 指向 addon）
  3) 打印 /tmp_bt/a7r4_addon.log 的最新内容

用法：
    ./a7r4.sh push                         # 用当前 build/addon_a7r4a_stage2.so
    ./a7r4.sh push <本地路径.so>
    ./a7r4.sh push <url>
"""
from __future__ import annotations

import argparse
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

import camera_link as cl  # noqa: E402


def quit_old_addon() -> None:
    """让正在运行的旧 addon 实例自卸（若没有旧实例则静默跳过）。"""
    ctx = None
    try:
        ctx, dev, backend, sh, model = cl.open_service_session(force=True)
        log_old = sh("/bin/busybox cat /tmp_bt/a7r4_addon.log 2>/dev/null | tail -n 3 || true")
        sh("rm -f /tmp_bt/addon_quit; /bin/busybox touch /tmp_bt/addon_quit")
        time.sleep(1.6)
        tail = sh("/bin/busybox cat /tmp_bt/a7r4_addon.log 2>/dev/null | tail -n 4 || true")
        sh("rm -f /tmp_bt/addon_quit")
        print("[*] old addon log tail before quit:")
        print("    " + (log_old.strip().replace("\n", "\n    ") or "(empty)"))
        print("[*] old addon log tail after quit:")
        print("    " + (tail.strip().replace("\n", "\n    ") or "(empty)"))
    except Exception as exc:  # noqa: BLE001
        print(f"[!] quit-old-addon skipped: {exc}")
    finally:
        if ctx is not None:
            try:
                ctx.__exit__(None, None, None)
            except Exception:  # noqa: BLE001
                pass


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("src", nargs="?", default=None,
                    help="addon.so 本地路径或 URL（默认 build/addon_a7r4a_stage2.so）")
    ap.add_argument("--no-quit", action="store_true", help="不先发 addon_quit（首次注入时用可省略）")
    ap.add_argument("--no-wait-log", action="store_true")
    ap.add_argument("--capture", nargs="?", const=str(ROOT.parent / "crash_capture.txt"), default=None,
                    help="注入后录制终端原始输出（默认 crash_capture.txt），抓崩溃现场")
    ap.add_argument("--capture-secs", type=float, default=16.0)
    args = ap.parse_args()

    if not args.src:
        so_path = ROOT / "build" / "addon_a7r4a_stage2.so"
    elif args.src.startswith("http://") or args.src.startswith("https://"):
        so_path = ROOT / "build" / "addon_fast_push.so"
        print(f"[*] downloading {args.src}")
        r = subprocess.call(["curl", "-sSL", "--max-time", "90", "-o", str(so_path), args.src])
        if r != 0 or not so_path.is_file() or so_path.stat().st_size == 0:
            print("[!] download failed (curl)", file=sys.stderr)
            return 2
    else:
        so_path = Path(args.src).expanduser().resolve()
    if not so_path.is_file():
        print(f"[!] addon not found: {so_path}", file=sys.stderr)
        return 2
    print(f"[*] addon = {so_path.name} ({so_path.stat().st_size} bytes)")

    if not args.no_quit:
        quit_old_addon()
        time.sleep(0.4)

    cmd = [
        sys.executable, str(TOOLS / "inject_sd_loader.py"),
        "--profile", str(ROOT / "profiles" / "a7r4a_v111.json"),
        "--force",
        "--loader", str(so_path),
    ]
    if args.capture:
        cmd += ["--capture", args.capture, "--capture-secs", str(args.capture_secs)]
    rc = subprocess.call(cmd)
    if rc == 0 and not args.no_wait_log and not args.capture:
        time.sleep(1.2)
        print("[*] ---- 完整 addon 日志（已过滤） ----")
        subprocess.call([sys.executable, str(TOOLS / "show_addon_log.py")])
    return rc


if __name__ == "__main__":
    raise SystemExit(main())