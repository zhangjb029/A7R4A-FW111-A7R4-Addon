#!/usr/bin/env python3
"""quick_opt.py — 往相机 /tmp_bt/a7r4_opts 写运行时开关（免拔电池、免重新 push）。

addon 每 500ms 重读该文件，改完约半秒生效。支持键：
    tabtext=0 / tabmgr=0 / tabroot=0 / tabplace=0 / tabpopup=0
例如：
    ./a7r4.sh opt "tabroot=0"          # 关闭第 7 页签树扩展
    ./a7r4.sh opt "tabtext=0 tabmgr=0" # 关闭文字/MGR 钩子
    ./a7r4.sh opt clear                # 清空（全部默认开启）
"""
from __future__ import annotations

import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

import camera_link as cl  # noqa: E402


def main() -> int:
    args = sys.argv[1:]
    ctx = None
    try:
        ctx, dev, backend, sh, model = cl.open_service_session(force=True)
        if not args or args[0] == "clear":
            sh("rm -f /tmp_bt/a7r4_opts")
            print("[*] 已清空 /tmp_bt/a7r4_opts（tab 各部分全部默认开启）")
        else:
            val = " ".join(args)
            esc = val.replace("'", "'\"'\"'")
            sh("/bin/busybox sh -c \"echo '%s' > /tmp_bt/a7r4_opts\"" % esc)
            out = sh("/bin/busybox cat /tmp_bt/a7r4_opts 2>/dev/null || true")
            print("[*] 已写入 /tmp_bt/a7r4_opts:", out.strip() or "(空)")
            print("[*] 约 0.5 秒内生效（addon 每 500ms 重读）")
        return 0
    finally:
        if ctx is not None:
            try:
                ctx.__exit__(None, None, None)
            except Exception:  # noqa: BLE001
                pass


if __name__ == "__main__":
    raise SystemExit(main())
