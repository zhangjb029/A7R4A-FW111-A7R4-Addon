#!/usr/bin/env python3
"""show_addon_log.py — 从相机上抓 /tmp_bt/a7r4_addon.log 并过滤关键行。

用法:
    .venv/bin/python tools/show_addon_log.py            # 默认过滤 TAB7/ROOT/MLT 等
    .venv/bin/python tools/show_addon_log.py ""         # 打印全文
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import camera_link as cl  # noqa: E402

DEFAULT_PAT = r"SDK_TAB7_(TROOT|TR_|ROOT_|ROOT_SRC|MLT|PLACE_|REARM|SET|EXEC|POPUP_HIT)|SDK_BC_|A7R4_TAB_OPT|A7R4_TAB7_|A7R4_SELFTEST|SDK_TAB7_(INSTALLED|INSTALL|RESTORED|TEXT_HOOK|MGR_HOOK|MLT_HOOK|POPUP_HOOK|MLTROOT|NO_MOD|NOT_READY|BAD_)|SDK_TAB7_ROOTCH|A7R4_CHK_SLOT|A7R4_SFX_INSTALL|A7R4_MASK_|A7R4_PB_STATE|A7R4_PBCTX_|A7R4_INPUT_RC|A7R4_GESTURE_ON|SDK_GESTURE|SDK_GES|A7R4_TP_DBG_|A7R4_Q_DBG_|A7R4_NQ_|A7R4_NQCK|A7R4_MW_|A7R4_PB_EV_HIT|A7R4_PB_EV_A2|A7R4_PB_ACT_HIT|A7R4_PB_ACT_A2|A7R4_PB_OPEN_HITS|A7R4_PB_CLOSE_HITS|A7R4_GES_RAW|A7R4_TP_MSGS|SDK_EV_HOOKS|A7R4_ADDON_QUIT|A7R4_FBR_|A7R4_MW_|A7R4_INNEW_|SDK_SFX_(INSTALL_OK|TRIG|PLAY|TIMING|MECH_SKIP|HIT|WAV_ERR|WAV_HDR|OPEN_ERR|SHORT|SD_LOADED|RESUMED|SUSPEND|DMM_|PHY_|SETTABLE_|NO_MOD|SLOT_|PM_HOOK|PARSE_HOOK|SCAN_RC|ROOTRC|SEL=|MODE)"


def main() -> int:
    pat = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_PAT
    driver_ctx = None
    try:
        driver_ctx, dev, backend, sh, cam_model = cl.open_service_session(force=True)
        out = sh("cat /tmp_bt/a7r4_addon.log 2>/dev/null", timeout=20)
        if not out or "No such file" in out or "(no " in out:
            print("[!] 相机上没有 /tmp_bt/a7r4_addon.log")
            return 1
        lines = out.splitlines()
        print(f"[*] 总行数 {len(lines)}")
        if pat:
            try:
                rx = re.compile(pat)
            except re.error as e:
                print(f"[!] 正则无效: {e}")
                return 2
            sel = [l for l in lines if rx.search(l)]
            print(f"[*] 匹配 {len(sel)} 行，显示最后 300 行:")
            for l in sel[-300:]:
                print(l)
        else:
            for l in lines:
                print(l)
        print("[*] ---- 日志末尾 10 行 ----")
        for l in lines[-10:]:
            print(l)
        return 0
    finally:
        if driver_ctx is not None:
            driver_ctx.__exit__(None, None, None)


if __name__ == "__main__":
    raise SystemExit(main())
