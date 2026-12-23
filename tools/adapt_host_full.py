# -*- coding: utf-8 -*-
"""生成 A7R4A FW 1.11 适配后的主机端工具树（只读复制 + 文本替换 + 新 profile；不执行任何主机脚本 / 不连相机）。

输入：
  analysis/external_sources/a7r4-addon_20261223/a7r4.sh 与 toolkit/**（只读）
  analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/port/build/addon_a7r4a_stage{1,2}.so
  analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/kmod/build/a7r4_fl4.ko（R4A 1.11 构建）
  analysis/a7r4a_fw111_a7r4_addon_port_20261223/inputs/r4a_111/**（R4A 1.11 证据）
  analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/evidence/offsets_addon_r4a_full.json
输出：
  rev2/main/host/**（全新目录，文件独占创建，不覆盖）
  rev2/main/host/host_manifest.json
"""
from __future__ import annotations

import hashlib
import json
import shutil
import sys
from pathlib import Path

MAIN = Path(__file__).resolve().parents[1]
ROOT = Path(__file__).resolve().parents[3]
AN = ROOT.parent
UP = AN / "external_sources" / "a7r4-addon_20261223"
UP_TK = UP / "toolkit"
PORT = MAIN / "port"
HOST = MAIN / "host"
IN = ROOT / "inputs" / "r4a_111"
OFFSETS = json.loads((MAIN / "evidence" / "offsets_addon_r4a_full.json").read_text(encoding="utf-8"))


def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def sha_file(p: Path) -> str:
    return sha(p.read_bytes())


def write_new(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "xb") as f:
        f.write(data)


def copy_new(src: Path, dst: Path) -> dict:
    data = src.read_bytes()
    write_new(dst, data)
    return {"src": str(src.relative_to(AN)), "dst": str(dst.relative_to(MAIN)),
            "bytes": len(data), "sha256": sha(data)}


def off(name: str) -> int:
    return int(OFFSETS["entries"][name]["r4a"])


# R4A 1.11 profile reference 值（见 build_offsets / 独立 dynsym 查询）
# 导出函数按上游 profile 约定写 even 地址（R4A dynsym 值 - 1 Thumb 位）。
PYTHON_DEPS_BLOCK = '''# A7R4A 1.11 port: repository-vendored third-party deps (no pip install required):
# analysis/a9_live_deps provides PyUSB/libusb_package; analysis/python_deps provides
# Cryptodome. Walk upward so the toolkit copy can find them.
_REPO_VENDOR_DIRS = []
for _anc in (Path(__file__).resolve().parent, *Path(__file__).resolve().parents):
    for _nm in ("a9_live_deps", "python_deps"):
        _cand = _anc / _nm
        if _cand.is_dir() and _cand not in _REPO_VENDOR_DIRS:
            _REPO_VENDOR_DIRS.append(_cand)
for _dep_dir in reversed(_REPO_VENDOR_DIRS):
    if str(_dep_dir) not in sys.path:
        sys.path.insert(0, str(_dep_dir))

'''

CAMERA_MODEL_FALLBACK_OLD = 'def query_camera_model(dev) -> str:\n    cam = SonySenserCamera(dev)\n    get_model = getattr(cam, "getModel", None)\n    if not callable(get_model):\n        return ""\n    try:\n        return str(get_model() or "").strip()\n    except Exception as exc:\n        print(f"[!] 无法读取机身型号: {exc}")\n        return ""\n'
CAMERA_MODEL_FALLBACK_NEW = 'def _read_build_id_via_terminal(dev) -> str:\n    """A7R4A 1.11 port: vendored PMCA subset has no SonySenserCamera.getModel();\n    fall back to the service terminal\'s /version.txt build id."""\n    try:\n        out = shell_command(dev, "/bin/busybox cat /version.txt 2>/dev/null || cat /version.txt", timeout=6)\n    except Exception as exc:\n        print(f"[!] 读取 /version.txt 失败: {exc}")\n        return ""\n    for line in out.replace("\\r", "\\n").splitlines():\n        s = line.strip()\n        if re.fullmatch(r"\\d{5}_\\d{2}\\.\\d{10}", s):\n            return s\n    return out.strip()\n\n\n_BUILD_MODEL_PREFIX = {"39103": "ILCE-7RM4A"}\n\n\ndef query_camera_model(dev) -> str:\n    cam = SonySenserCamera(dev)\n    get_model = getattr(cam, "getModel", None)\n    if callable(get_model):\n        try:\n            model = str(get_model() or "").strip()\n            if model:\n                return model\n        except Exception as exc:\n            print(f"[!] 无法读取机身型号: {exc}")\n    # fallback: /version.txt build prefix maps to model (39103 = ILCE-7RM4A, FW 1.11 evidence)\n    build = _read_build_id_via_terminal(dev)\n    if build:\n        m = re.match(r"^(\\d{5})_", build)\n        model = _BUILD_MODEL_PREFIX.get(m.group(1)) if m else None\n        if model:\n            return f"{model} (build {build})"\n        return f"(unknown build {build})"\n    return ""\n'


def adapt_text(rel: str, text: str) -> tuple[str, list[dict]]:
    """通用：旧 profile 名（含 docstring 路径）→ a7r4a_v111；按文件追加特定默认值替换。"""
    applied: list[dict] = []
    generic = [("profiles/a7r4_v120.json", "profiles/a7r4a_v111.json"),
               ("a7r4_v120.json", "a7r4a_v111.json")]
    for old, new in generic:
        n = text.count(old)
        if n:
            text = text.replace(old, new)
            applied.append({"from": old, "to": new, "count": n})
    rules: list[tuple[str, str]] = []
    if rel == "tools/quick_push.py":
        rules += [('addon_a7r4_stage2.so', 'addon_a7r4a_stage2.so')]
    elif rel == "tools/probe_camera.py":
        rules += [('default="ILCE-7RM4", help=', 'default="ILCE-7RM4A", help='),
                  ('ROOT / "firmware" / "a7r4"', 'ROOT / "firmware" / "a7r4a"'),
                  ('python tools/probe_camera.py --model-match ILCE-7RM4 --key-only',
                   'python tools/probe_camera.py --model-match ILCE-7RM4A --key-only')]
    elif rel == "tools/camera_link.py":
        anchor = "try:\n    from env_config import load_local_env  # type: ignore\n"
        if anchor not in text:
            raise SystemExit("camera_link anchor missing")
        text = text.replace(anchor, PYTHON_DEPS_BLOCK + anchor, 1)
        if CAMERA_MODEL_FALLBACK_OLD not in text:
            raise SystemExit("camera_link query_camera_model anchor missing")
        text = text.replace(CAMERA_MODEL_FALLBACK_OLD, CAMERA_MODEL_FALLBACK_NEW, 1)
    for old, new in rules:
        n = text.count(old)
        if n == 0:
            raise SystemExit(f"{rel}: anchor not found: {old!r}")
        text = text.replace(old, new)
        applied.append({"from": old, "to": new, "count": n})
    return text, applied


def build_profile() -> dict:
    def sha_of(p: Path) -> str:
        return sha_file(p)
    prof = {
        "schema": 1,
        "profile": "a7r4a_v111",
        "model": "ILCE-7RM4A",
        "model_match": "ILCE-7RM4A",
        "firmware": "1.11",
        "firmware_code": None,
        "verified": True,
        "notes": (
            "A7R4A (ILCE-7RM4A) v1.11 profile for the A7R4-Addon full port (OFFLINE STATIC ONLY; "
            "no camera testing has been performed). Host/module offsets were derived statically "
            "from the FF01 backup of nflasha15 (R4A 1.11 /usr ext2, build 39103_04.2025031501) "
            "via rev2/main/evidence/offsets_addon_r4a_full.json, using A7R4 v1.20 as the primary "
            "cross-check evidence (R4 1.20 -> R4A 1.11). The embedded FL4.KO is rebuilt against "
            "the R4A 1.11 av-cam.bin hook sites and the dual-HUD payload is byte-identical to the "
            "R4 1.20 viewStlrec.uxc-derived payload (R4A uxc hash equals R4). verified=true means "
            "statically derived against the R4A 1.11 binaries (same upstream convention), NOT "
            "device-verified. sd_loader.* "
            "fields are inherited from the R4 1.20 profile; the upstream repo does not ship "
            "src/sd_loader/sd_loader.c, so the SD route was not rebuilt and its fsys struct "
            "offsets (pf_drive_letter_off/ctx_ptr_off/find_cache_off/fstype_off/dev_mutex_off) "
            "remain unverified for R4A 1.11. The USB Service Mode quick_push route uses only "
            "host.libc / host.libdl offsets."
        ),
        "offset_basis": {"host": "rx_map_base", "modules": "load_base"},
        "host": {
            "im_process": "im.elf",
            "tmp_bt": "/tmp_bt",
            "wake_lock": "/sys/power/wake_lock",
            "required_libs": [],
            "libc": {"map_suffix": "/libc-2.11.2.so", "svc_off": "0x00024F78"},
            "libdl": {"map_suffix": "/libdl-2.11.2.so",
                      "dlopen_off": "0x00000BB1", "dlerror_off": "0x00000DED"},
            "pthread_map_suffix": None,
            "pthread_create_off": None,
        },
        "sd_loader": {
            "sd_dir": "A7R4_SD",
            "manifest": "manifest.txt",
            "payload": "addon.so",
            "max_payload": 786432,
            "fsys": {
                "map_suffix": "/libInfraFsys.so",
                "get_drv_from_path": f"0x{off('FSYS_GET_DRV_FROM_PATH'):08X}",
                "get_dev_mutex_id": f"0x{off('FSYS_GET_DEV_MUTEX_ID'):08X}",
                "unlock_device": f"0x{off('FSYS_UNLOCK_DEVICE'):08X}",
                "set_context": f"0x{off('FSYS_SET_CONTEXT'):08X}",
                "pf_drive_letter_off": "0x0000000A",
                "ctx_ptr_off": "0x00000250",
                "find_cache_off": "0x00000254",
                "fstype_off": "0x00000DE8",
                "dev_mutex_off": "0x00000E1C",
                "get_mount_drives": f"0x{off('FSYS_GET_MOUNT_DRIVES'):08X}",
                "prfile_fsfirst": f"0x{off('FSYS_PRFILE_FSFIRST'):08X}",
                "prfile_fsnext": f"0x{off('FSYS_PRFILE_FSNEXT'):08X}",
                "pf2_fopen": f"0x{off('FSYS_PF2_FOPEN'):08X}",
                "pf2_fread": f"0x{off('FSYS_PF2_FREAD'):08X}",
                "pf2_fclose": f"0x{off('FSYS_PF2_FCLOSE'):08X}",
                "tntfs_fopen_got": f"0x{off('FSYS_TNTFS_FOPEN_GOT'):08X}",
                "tntfs_fread_got": f"0x{off('FSYS_TNTFS_FREAD_GOT'):08X}",
                "tntfs_fclose_got": f"0x{off('FSYS_TNTFS_FCLOSE_GOT'):08X}",
            },
        },
        "reference": {
            "libc_svc_va": "0x00024F78",
            "libdl_dlopen_va": "0x00000BB1",
            "libdl_dlerror_va": "0x00000DED",
            "libObj_got_osal_rcv_msg_tmo": f"0x{off('LIBOBJ_OSAL_RCV_GOT'):08X}",
            "libObj_got_osal_snd_msg": f"0x{off('LIBOBJ_OSAL_SND_GOT'):08X}",
            "libObj_got_osal_free_msg": f"0x{off('LIBOBJ_OSAL_FREE_GOT'):08X}",
            "libObj_got_ioctl": f"0x{off('LIBOBJ_IOCTL_GOT'):08X}",
            "libObj_got_TextSprite_setString_str": "0x013B0FC0",
            "libObj_got_TextSprite_setString_res": f"0x{off('LIBOBJ_TEXT_SETSTR_ID_GOT'):08X}",
            "libObj_got_Backup_read": f"0x{off('LIBOBJ_BACKUP_READ_GOT'):08X}",
            "libObj_got_Backup_write": f"0x{off('LIBOBJ_BACKUP_WRITE_GOT'):08X}",
            "libObj_exp_TextSprite_setString_str": "0x006345B8",
            "libObj_exp_TextSprite_setString_res": "0x00634420",
            "viewUnified2_exp_CmnSettingNodeUtil_initSettingNodeData": "0x004FEBF8",
            "viewUnified2_exp_PAS_MenuListTab_openLevel2Popup": "0x006E2CEC",
            "viewUnified2_exp_PAS_MenuListTab_getHighlightItemPos": "0x006E0F32",
        },
        "fixtures": {
            "source": ("FF01 backup of ILCE-7RM4A 1.11 nflasha15 ext2 (build 39103_04.2025031501); "
                       "no official update .exe filename asserted"),
            "lib_sha256": {
                "libInfraFsys.so": sha_of(IN / "usr" / "lib" / "libInfraFsys.so"),
                "libc-2.11.2.so": sha_of(IN / "rootfs" / "lib" / "libc-2.11.2.so"),
                "libdl-2.11.2.so": sha_of(IN / "rootfs" / "lib" / "libdl-2.11.2.so"),
                "libObj.so": sha_of(IN / "usr" / "lib" / "libObj.so"),
                "viewUnified2.so": sha_of(IN / "usr" / "lib" / "viewUnified2.so"),
            },
        },
    }
    return prof


def main() -> int:
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass
    if not (PORT / "build" / "build_manifest.json").is_file():
        raise SystemExit("run tools/build_port_so.py first")
    if HOST.exists():
        raise SystemExit(f"host output dir already exists: {HOST}")

    copied = []
    adapted = []
    # 1) toolkit/tools/*.py（顶层脚本文件），vendor/** 全量纯文本复制
    for sub, dst_sub in (("tools", "toolkit/tools"), ("vendor", "toolkit/vendor")):
        for p in sorted((UP_TK / sub).rglob("*")):
            if not p.is_file():
                continue
            rel = p.relative_to(UP_TK / sub).as_posix()
            if sub == "tools" and p.suffix == ".py":
                raw = p.read_bytes()
                text = raw.decode("utf-8-sig").replace("\r\n", "\n")
                text2, rules = adapt_text("tools/" + rel, text)
                if text2 != text:
                    write_new(HOST / dst_sub / rel, text2.encode("utf-8"))
                    adapted.append({"file": f"{dst_sub}/{rel}", "source_sha256": sha(raw),
                                    "dest_sha256": sha(text2.encode("utf-8")),
                                    "bytes": len(text2.encode("utf-8")),
                                    "replacements": rules,
                                    "reason": "A7R4A 1.11 profile/defaults" if rules else
                                            "reason: vendored-deps path"})
                else:
                    copied.append(copy_new(p, HOST / dst_sub / rel))
            else:
                copied.append(copy_new(p, HOST / dst_sub / rel))
    for fn in ("a7r4.sh",):
        raw = (UP / fn).read_bytes()
        text = raw.decode("utf-8").replace("\r\n", "\n")
        text2 = text.replace("a7r4.sh", "a7r4a.sh").replace("A7R4 终端注入脚本", "A7R4A 终端注入脚本（R4A 1.11 移植，离线适配）")
        dst = HOST / "a7r4a.sh"
        write_new(dst, text2.encode("utf-8"))
        adapted.append({"file": "a7r4a.sh", "source_sha256": sha(raw),
                        "dest_sha256": sha(text2.encode("utf-8")),
                        "bytes": len(text2.encode("utf-8")),
                        "replacements": [{"from": "a7r4.sh", "to": "a7r4a.sh"}]})

    # 2) 新 profile（保留上游 profile 不动）
    prof = build_profile()
    prof_bytes = (json.dumps(prof, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
    write_new(HOST / "toolkit" / "profiles" / "a7r4a_v111.json", prof_bytes)

    # 3) 编译产物放入 toolkit/build（不复制上游预编译 R4 .so/.ko）
    built = []
    for stage in (1, 2):
        src = PORT / "build" / f"addon_a7r4a_stage{stage}.so"
        dst = HOST / "toolkit" / "build" / f"addon_a7r4a_stage{stage}.so"
        built.append(copy_new(src, dst))
    # R4A-built kernel module (also embedded in stage2; provided for inspection/SD fallback reference)
    built.append(copy_new(MAIN / "kmod" / "build" / "a7r4_fl4.ko",
                          HOST / "toolkit" / "build" / "a7r4_fl4.ko"))
    # 4) 参考：构建清单副本
    copy_new(PORT / "build" / "build_manifest.json", HOST / "toolkit" / "build" / "build_manifest.json")

    manifest = {
        "generated_by": "rev2/main/tools/adapt_host_full.py",
        "scope": "OFFLINE_STATIC_AND_PACKAGING_ONLY_NO_DEVICE_IO",
        "target": "ILCE-7RM4A FW 1.11 (build 39103_04.2025031501)",
        "upstream": str(UP),
        "profile": {"path": "toolkit/profiles/a7r4a_v111.json", "sha256": sha(prof_bytes)},
        "adapted_text_files": adapted,
        "copied_files": copied,
        "built_artifacts": built,
        "not_copied": [
            "toolkit/build/addon_a7r4_stage2.so (upstream R4 1.20 prebuilt; replaced by R4A full port build)",
            "toolkit/build/a7r4_fl4.ko (upstream R4 1.20 prebuilt; replaced by R4A rebuilt module)",
        ],
        "unsupported_tools": [
            {"tool": "toolkit/tools/build_sd_loader.py / make_sd_card.py SD-boot loader",
             "reason": "upstream repo does not ship src/sd_loader/sd_loader.c; SD loader not rebuilt; "
                       "quick_push USB Service Mode route is the supported path"},
        ],
        "host_facts": {"libc_svc_off": "0x00024F78", "libdl_dlopen_off": "0x00000BB1",
                       "libdl_dlerror_off": "0x00000DED",
                       "remote_key_probe_keys": "0x1a00000d..0x1a000031 present verbatim in R4A 1.11 libObj.so "
                                                "(e.g. file offsets 0x142e7f8/0x142e800/0x142e808) and in R4A "
                                                "focus_bracket constants; static-only, not device-verified"},
    }
    man = HOST / "host_manifest.json"
    with open(man, "x", encoding="utf-8") as f:
        json.dump(manifest, f, ensure_ascii=False, indent=1)
    print(f"[OK] {man}")
    print(f"  adapted={len(adapted)} copied={len(copied)} built={len(built)} profile={prof['profile']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
