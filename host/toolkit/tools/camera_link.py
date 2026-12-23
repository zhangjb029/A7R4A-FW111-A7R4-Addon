#!/usr/bin/env python3
"""camera_link.py — 与相机 USB Service Mode 打交道的公共函数。

这部分代码整理自 1219864497a-tech/a7r3-toolkit 的 tools/deploy_ram.py（GPL-3.0）
与 tools/ram_loader/terminal_shell.py，只做了去 A7R3 硬编码、型号可配置的改动。
仅做只读探测与纯 RAM 注入，不写 Flash。
"""
from __future__ import annotations

import hashlib
import io
import os
import re
import struct
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
VENDOR = ROOT / "vendor"
for _p in (str(VENDOR), str(Path(__file__).resolve().parent)):
    if _p not in sys.path:
        sys.path.insert(0, _p)

# A7R4A 1.11 port: repository-vendored third-party deps (no pip install required):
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

# Windows: if the pip-installed libusb-package is present, expose its bundled
# libusb-1.0.dll to PyUSB's default backend lookup (ctypes/WinDLL).
if sys.platform == "win32":
    try:
        import libusb_package  # type: ignore
        _libusb_path = libusb_package.get_library_path()
        if _libusb_path is not None:
            _libusb_dir = str(Path(_libusb_path).parent)
            if _libusb_dir not in os.environ.get("PATH", "").split(os.pathsep):
                os.environ["PATH"] = _libusb_dir + os.pathsep + os.environ.get("PATH", "")
            if hasattr(os, "add_dll_directory"):
                os.add_dll_directory(_libusb_dir)
    except Exception:
        pass

try:
    from env_config import load_local_env  # type: ignore
    load_local_env(ROOT)
except Exception:
    pass

from ram_loader.terminal_shell import shell_command  # noqa: E402
from ram_loader.build_mem_writer import build_mem_writer_elf  # noqa: E402
from ram_loader.build_show_hex import build_show_hex_elf  # noqa: E402
from ram_loader.build_ram_tools import (  # noqa: E402
    build_dlopen_stub_bytes,
    build_remote_dlopen_elf,
    build_remote_svc_elf,
)

_USB_IMPORT_ERR: Exception | None = None
try:
    from pmca.commands.usb import UsbDriverList, getDevice, importDriver, listDevices
    from pmca.platform.backend.senser import SenserPlatformBackend
    from pmca.usb.driver.generic import libusb as _pmca_libusb
    from pmca.usb.sony import (
        SONY_ID_PRODUCT_SENSER,
        SONY_ID_VENDOR,
        SonyMscExtCmdDevice,
        SonyMtpExtCmdDevice,
        SonySenserAuthDevice,
        SonySenserCamera,
        SonySenserDevice,
    )

    # Never drop USB controller on exit.
    SonySenserAuthDevice.stop = lambda self: None
except Exception as exc:  # pragma: no cover
    _USB_IMPORT_ERR = exc
    UsbDriverList = getDevice = importDriver = listDevices = None  # type: ignore
    SenserPlatformBackend = None  # type: ignore
    _pmca_libusb = None  # type: ignore
    SONY_ID_PRODUCT_SENSER = (0x02A9, 0x0336)
    SONY_ID_VENDOR = 0x054C
    SonyMscExtCmdDevice = SonyMtpExtCmdDevice = SonySenserAuthDevice = None  # type: ignore
    SonySenserCamera = SonySenserDevice = None  # type: ignore

TMPBT_PATH_RE = re.compile(r"^/tmp_bt/[A-Za-z0-9._-]+$")


def require_usb_runtime() -> None:
    if _USB_IMPORT_ERR is not None:
        raise RuntimeError(
            f"USB 运行时依赖加载失败 ({_USB_IMPORT_ERR})。"
            "请先 pip install -r requirements.txt（pyusb、keystone-engine），"
            "Linux 还需要 libusb-1.0-0 与 udev 权限。"
        )


def open_usb_drivers():
    require_usb_runtime()
    if sys.platform == "win32":
        contexts = []
        try:
            from pmca.usb.driver.windows.msc import MscContext as WinMscContext  # type: ignore

            contexts.append(WinMscContext())
        except Exception:
            pass
        contexts.extend(
            [
                _pmca_libusb.MscContext(),
                _pmca_libusb.MtpContext(),
                _pmca_libusb.VendorSpecificContext(),
            ]
        )
        print("Using drivers " + ", ".join(c.name for c in contexts))
        return UsbDriverList(*contexts)
    if sys.platform == "darwin":
        # macOS：OS-X-MSC（Sony kext）只支持 SCSI 直通，没有服务模式握手需要的
        # vendorRequestOut（USB 控制传输），所以强制走 libusb（需 root 权限）。
        return importDriver("libusb")
    return importDriver(None)


def _read_build_id_via_terminal(dev) -> str:
    """A7R4A 1.11 port: vendored PMCA subset has no SonySenserCamera.getModel();
    fall back to the service terminal's /version.txt build id."""
    try:
        out = shell_command(dev, "/bin/busybox cat /version.txt 2>/dev/null || cat /version.txt", timeout=6)
    except Exception as exc:
        print(f"[!] 读取 /version.txt 失败: {exc}")
        return ""
    for line in out.replace("\r", "\n").splitlines():
        s = line.strip()
        if re.fullmatch(r"\d{5}_\d{2}\.\d{10}", s):
            return s
    return out.strip()


_BUILD_MODEL_PREFIX = {"39103": "ILCE-7RM4A"}


def query_camera_model(dev) -> str:
    cam = SonySenserCamera(dev)
    get_model = getattr(cam, "getModel", None)
    if callable(get_model):
        try:
            model = str(get_model() or "").strip()
            if model:
                return model
        except Exception as exc:
            print(f"[!] 无法读取机身型号: {exc}")
    # fallback: /version.txt build prefix maps to model (39103 = ILCE-7RM4A, FW 1.11 evidence)
    build = _read_build_id_via_terminal(dev)
    if build:
        m = re.match(r"^(\d{5})_", build)
        model = _BUILD_MODEL_PREFIX.get(m.group(1)) if m else None
        if model:
            return f"{model} (build {build})"
        return f"(unknown build {build})"
    return ""


def ensure_service_terminal(driver, model_match: str | None = None, force: bool = False):
    """进入 Service Mode 终端并返回 SonySenserDevice。model_match 为空时不校验型号。"""
    require_usb_runtime()
    try:
        dev = getDevice(driver)
    except Exception as exc:
        raise RuntimeError(f"枚举 Sony 设备失败 ({exc})") from exc
    if not dev:
        raise RuntimeError(
            "未发现 Sony 设备：确认相机已开机、USB 线支持数据传输、"
            "相机 MENU -> 设置 -> USB连接 设为「大容量存储 (Mass Storage)」。"
        )
    if isinstance(dev, SonyMtpExtCmdDevice):
        raise RuntimeError(
            "相机处于 MTP 模式：请在相机 MENU -> 设置 -> USB连接 切换到「大容量存储 (Mass Storage)」后重试。"
        )

    if isinstance(dev, SonySenserDevice):
        try:
            for _ in range(5):
                dev.readTerminal()
                time.sleep(0.05)
            shell_command(dev, "echo PING", timeout=2)
            print("[+] Service terminal already active.")
        except Exception:
            auth = SonySenserAuthDevice(dev.driver)
            auth.start()
            auth.authenticate()
            SonySenserCamera(dev).setTerminalEnable(True)
            time.sleep(0.5)
            for _ in range(5):
                dev.readTerminal()
                time.sleep(0.05)
    elif isinstance(dev, SonyMscExtCmdDevice):
        if not hasattr(dev.driver, "vendorRequestOut"):
            raise RuntimeError(
                "当前 Mass Storage 接口被系统原生存储驱动占用，无法发送 Service Mode 指令。"
                "Linux：先 umount 相机磁盘卷（并以有权限的用户运行）；"
                "macOS/Windows 见 a7r3-toolkit 的驱动说明。"
            )
        try:
            auth = SonySenserAuthDevice(dev.driver)
            auth.start()
            auth.authenticate()
        except Exception as exc:
            raise RuntimeError(f"发送 Service Mode 认证握手失败 ({exc})") from exc
        senser_dev = None
        deadline = time.monotonic() + 25.0
        while time.monotonic() < deadline:
            time.sleep(0.5)
            try:
                devices = [d for d in listDevices(driver, True) if isinstance(d, SonySenserDevice)]
                if len(devices) == 1:
                    senser_dev = devices[0]
                    break
            except Exception:
                pass
        if not senser_dev:
            raise RuntimeError("等待 Service Mode 设备超时 (25s)")
        senser_auth = SonySenserAuthDevice(senser_dev.driver)
        senser_auth.start()
        senser_auth.authenticate()
        SonySenserCamera(senser_dev).setTerminalEnable(True)
        time.sleep(0.5)
        for _ in range(5):
            senser_dev.readTerminal()
            time.sleep(0.05)
        dev = senser_dev
    else:
        raise RuntimeError(f"不支持的 Sony USB 设备状态: {type(dev).__name__}")

    model = query_camera_model(dev)
    print(f"[*] 机身型号信息: {model!r}")
    if model_match:
        if not model:
            if not force:
                raise RuntimeError("读不到机身型号，无法确认机型（可加 --force 跳过）")
        elif model_match.upper() not in model.upper():
            if not force:
                raise RuntimeError(
                    f"机身型号校验未通过: {model!r} 不含 {model_match!r}（可加 --force 跳过）"
                )
    return dev


def open_service_session(model_match: str | None = None, force: bool = False):
    """返回 (driver_ctx, dev, backend, sh, model)。调用方负责 driver_ctx.__exit__。"""
    driver_ctx = open_usb_drivers()
    driver = driver_ctx.__enter__()
    try:
        dev = ensure_service_terminal(driver, model_match=model_match, force=force)
        backend = SenserPlatformBackend(SonySenserCamera(dev))
        sh = lambda cmd, timeout=15: shell_command(dev, cmd, timeout=timeout)  # noqa: E731
        return driver_ctx, dev, backend, sh, query_camera_model(dev)
    except Exception:
        driver_ctx.__exit__(None, None, None)
        raise


def upload_tmpbt(backend, sh, remote_path: str, data: bytes, executable: bool = False) -> None:
    if not TMPBT_PATH_RE.fullmatch(remote_path) or ".." in remote_path:
        raise ValueError(f"拒绝不安全的远程路径: {remote_path!r}")
    if not data:
        raise ValueError("拒绝向 /tmp_bt 上传空数据")
    want_md5 = hashlib.md5(data).hexdigest()
    cur = sh(f"if [ -f {remote_path} ]; then /bin/busybox md5sum {remote_path}; fi")
    if not re.fullmatch(want_md5 + r"\s+" + re.escape(remote_path), cur.strip()):
        backend.writeFile(remote_path, io.BytesIO(data))
        got = sh(f"/bin/busybox md5sum {remote_path}")
        if not re.fullmatch(want_md5 + r"\s+" + re.escape(remote_path), got.strip()):
            raise RuntimeError(f"MD5 mismatch for {remote_path}")
    if executable:
        rc = sh(f"/bin/busybox chmod 700 {remote_path}; echo RC_$?")
        if "RC_0" not in rc:
            raise RuntimeError(f"chmod 700 failed: {rc!r}")


def read_camera_file_verified(backend, sh, remote_path: str) -> bytes:
    """只读读取相机上的文件并用 MD5 校验。"""
    md5_out = sh(f"/bin/busybox md5sum {remote_path}")
    m = re.search(rf"([0-9a-f]{{32}})\s+{re.escape(remote_path)}", md5_out)
    if not m:
        raise RuntimeError(f"无法获取 {remote_path} 的 MD5: {md5_out!r}")
    want = m.group(1)
    buf = io.BytesIO()
    backend.readFile(remote_path, buf)
    data = buf.getvalue()
    if not data:
        raise RuntimeError(f"从相机读取 {remote_path} 返回空数据")
    got = hashlib.md5(data).hexdigest()
    if got != want:
        raise RuntimeError(f"{remote_path} MD5 校验失败: 期望 {want}, 实际 {got}")
    return data


def parse_map_rx_base(maps_text: str, suffix: str) -> int | None:
    """取 maps 里首条 `r-xp` 且路径以 suffix 结尾的行起点（deploy_ram 语义）。"""
    for line in maps_text.splitlines():
        parts = line.split()
        if len(parts) >= 6 and parts[-1].endswith(suffix) and parts[1] == "r-xp":
            return int(parts[0].split("-")[0], 16)
    return None


def get_verified_im_pid(sh, force: bool = False) -> int:
    raw = sh("/bin/busybox pidof im.elf").strip()
    tokens = [t for t in raw.split() if t.isdigit()]
    if len(tokens) != 1:
        raise RuntimeError(f"异常的 im.elf PID 数量: {raw!r}")
    pid = int(tokens[0])
    if pid <= 0:
        raise RuntimeError(f"非法 PID: {pid}")
    comm = sh(f"/bin/busybox cat /proc/{pid}/comm 2>/dev/null || true").strip()
    if comm != "im.elf":
        raise RuntimeError(f"/proc/{pid}/comm 校验失败: 期望 im.elf，实际 {comm!r}")
    if not (10 <= pid <= 2000) and not force:
        raise RuntimeError(f"非预期 im.elf PID={pid}（--force 可跳过）")
    exe = sh(f"/bin/busybox readlink /proc/{pid}/exe 2>/dev/null || true").strip()
    if exe and not exe.endswith("/im.elf") and not force:
        raise RuntimeError(f"/proc/{pid}/exe 校验失败: {exe!r}（--force 可跳过）")
    return pid


def check_tmpbt_space(sh, need_bytes: int) -> None:
    mounts = sh("/bin/busybox grep ' /tmp_bt ' /proc/mounts").strip()
    is_tmpfs = bool(re.search(r"^\S+\s+/tmp_bt\s+tmpfs\s", mounts, re.M))
    if is_tmpfs:
        sh("mount -o remount,size=16M /tmp_bt")
    elif not mounts:
        if "DIR_OK" not in sh("if [ -d /tmp_bt ]; then echo DIR_OK; fi"):
            raise RuntimeError("/tmp_bt 目录不存在，拒绝继续")
        print("[*] /tmp_bt 未挂载（蓝牙关闭/飞行模式？），挂载 16M 纯内存 tmpfs ...")
        sh("mount -t tmpfs -o size=16M none /tmp_bt")
        mounts = sh("/bin/busybox grep ' /tmp_bt ' /proc/mounts").strip()
        if not re.search(r"^\S+\s+/tmp_bt\s+tmpfs\s", mounts, re.M):
            raise RuntimeError(f"挂载 /tmp_bt tmpfs 失败: {mounts!r}")
    else:
        raise RuntimeError(f"/tmp_bt 不是 tmpfs，拒绝继续: {mounts!r}")
    df_out = sh("/bin/busybox df -k /tmp_bt 2>/dev/null || true")
    avail_kb = None
    for line in df_out.splitlines()[1:]:
        cols = line.split()
        if len(cols) >= 4 and cols[3].isdigit():
            avail_kb = int(cols[3])
            break
    need_kb = (need_bytes // 1024) + 1024
    if avail_kb is not None and avail_kb < need_kb:
        raise RuntimeError(f"/tmp_bt 可用空间不足: {avail_kb} KB < {need_kb} KB")


def parse_syscall_result(text: str) -> int:
    rc = re.search(r"(?:^|\s)SVC_RC_(\d+)\s*$", text)
    scalar = re.search(r"(?:^|\s)([a-f0-9]{8})\s+SVC_RC_0\s*$", text)
    if not rc or int(rc[1]) != 0 or not scalar:
        raise RuntimeError(f"Remote syscall failed: {text!r}")
    val = int(scalar[1], 16)
    if val >= 0xFFFFF001:
        raise OSError((1 << 32) - val, f"errno {(1 << 32) - val}")
    return val


def read_mem_bytes(sh, reader: str, addr: int, length: int) -> bytes:
    hex_str = sh(f"{reader} 0x{addr:x} {length}").strip().replace(" ", "").replace("\n", "")
    data = bytes.fromhex(hex_str)
    if len(data) != length:
        raise RuntimeError(f"Short read at {addr:#x}: {len(data)}/{length}")
    return data


def validate_arm32_shared_elf(so_path: Path) -> bytes:
    if not so_path.is_file():
        raise FileNotFoundError(f"找不到文件: {so_path}")
    size = so_path.stat().st_size
    if not (1024 <= size <= 4 * 1024 * 1024):
        raise ValueError(f"文件大小越界 ({size} bytes)")
    data = so_path.read_bytes()
    if len(data) < 52 or data[:4] != b"\x7fELF":
        raise ValueError("不是 ELF 文件")
    if data[4] != 1 or data[5] != 1:
        raise ValueError("不是 ELF32 小端")
    e_type, e_machine = struct.unpack_from("<HH", data, 16)
    if e_type != 3:
        raise ValueError(f"不是 ET_DYN 共享库 (e_type={e_type})")
    if e_machine != 40:
        raise ValueError(f"不是 ARM 架构 (e_machine={e_machine})")
    return data


__all__ = [
    "ROOT", "VENDOR", "require_usb_runtime", "open_usb_drivers", "open_service_session",
    "query_camera_model", "upload_tmpbt", "read_camera_file_verified", "parse_map_rx_base",
    "get_verified_im_pid", "check_tmpbt_space", "parse_syscall_result", "read_mem_bytes",
    "validate_arm32_shared_elf", "build_dlopen_stub_bytes", "build_remote_dlopen_elf",
    "build_remote_svc_elf", "build_mem_writer_elf", "build_show_hex_elf",
]