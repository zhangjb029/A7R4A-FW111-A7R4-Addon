#!/usr/bin/env python3
"""Static analysis helper for Sony firmware libraries (ARM32 ELF, stripped).

It does three things that are mechanical and reliable, so you don't have to hunt
for them by hand in Ghidra:

  1. fingerprint every .so (size, sha256, load layout, rx mapping vaddr)
  2. resolve candidate offsets for the sd_loader profile:
       - GOT / PLT slots  -> from .rel.dyn / .rel.plt (R_ARM_GLOB_DAT / JUMP_SLOT / ABS32)
       - exported symbols -> from .dynsym (st_value)
     and print them in BOTH conventions:
       load_base (offset from ELF vaddr 0 / lowest mapping)
       rx_base   (offset from the r-xp mapping start — what a7r3-toolkit's
                  parse_map_rx_base() uses for libc svc / libdl dlopen)
  3. scan libc for `svc #0` gadgets (for the remote-syscall trampoline).

Usage:
    python tools/analyze_libs.py --libs firmware/a7r4/lib --profile profiles/a7r4a_v111.json
    python tools/analyze_libs.py --libs firmware/a7r4/lib --maps firmware/a7r4/maps.txt
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from pathlib import Path

try:
    from elftools.elf.elffile import ELFFile
    from elftools.elf.relocation import RelocationSection
except ImportError:  # pragma: no cover
    print("需要 pyelftools：pip install pyelftools", file=sys.stderr)
    raise SystemExit(2)

ROOT = Path(__file__).resolve().parent.parent

EM_ARM = 40

# 关键词 -> 该符号在 A7R3 参考表里对应的“用途”。analyze 时按名字子串匹配（mangled C++ 名也含标识符文本）。
KEYWORD_HINTS = {
    # sd_loader 直接依赖
    "dlopen": "libdl: dlopen (host.libdl.dlopen_off)",
    "dlerror": "libdl: dlerror (host.libdl.dlerror_off)",
    "dlsym": "libdl: dlsym (可选)",
    "Fsys_GetMountDrives": "sd_loader: 枚举已挂载盘符位掩码",
    "fsys_GetDriveInfoFromPath": "sd_loader: 由路径取 drv 结构",
    "fsys_GetDeviceMutexId": "sd_loader: 取设备互斥量 id",
    "fsysDep_UnlockDevice": "sd_loader: 释放设备互斥量",
    "fsysDep_SetContext": "sd_loader: 绑定线程 fs 上下文",
    "PrFILE_fsfirst": "sd_loader: 长文件名目录枚举 (起始)",
    "PrFILE_fsnext": "sd_loader: 长文件名目录枚举 (继续)",
    "pf2_fopen": "sd_loader: 长文件名打开",
    "pf2_fread": "sd_loader: 长文件名读取",
    "pf2_fclose": "sd_loader: 长文件名关闭",
    "tntfs_fopen": "sd_loader: TNTFS 兜底 open (GOT)",
    "tntfs_fread": "sd_loader: TNTFS 兜底 read (GOT)",
    "tntfs_fclose": "sd_loader: TNTFS 兜底 close (GOT)",
    # 菜单主体（移植完整功能时用）
    "ioctl": "libObj: fb ioctl GOT",
    "osal_rcv_msg_tmo": "libObj: 输入总线 GOT",
    "osal_free_msg": "libObj: 释放消息 GOT",
    "osal_valloc": "libObj: 消息分配 GOT",
    "osal_snd_msg": "libObj: 发消息 GOT",
    "SetString": "libObj: TextSprite::SetString（原生字库文本）",
    "Backup_read": "libObj: Backup_read",
    "PlayStillSingle": "libObj: 回放",
    "ParseRecCntInfoPinCommand": "libObj: 快门记录虚拟槽",
    "getResID": "libObj: 布局资源读取 GOT",
    "RecDtor": "libObj: 布局记录析构 GOT",
    "GetImageSize": "libObj: ResourceManager::getImageSize",
    "setScalingFlag": "libObj: GEN_Icon::setScalingFlag",
    "setImageFilter": "libObj: GEN_Icon::setImageFilter",
    "InfraInput": "libObj: InfraInput",
    "InfraTp": "libObj: InfraTp",
    "UserGetLayoutMode": "viewUnified2: DISP 布局模式",
    "GetDispType": "viewUnified2: 回放显示类型",
    "ViewSinglePb": "viewUnified2: 单张回放视图",
    "PAS_MenuListTab": "viewUnified2: 顶栏 Tab 控件",
    "CmnViewProcessDataMgr": "viewUnified2: 设置项数据管理器",
    "CmnViewSettingNode": "viewUnified2: 设置树节点",
    "CertificationLogo": "viewUnified2: 隐藏的“认证标识”条目（旧路线）",
    "FeaCore": "libmpr: EXIF 回调",
    "SendCallback": "libmpr: FeaCore 槽",
    "sndAsyncDataflowMsg": "libBizFw: 异步音频 IPC",
    "AdfCh": "libBizFw: ADF 音频通道",
    "DmmCh": "libBizFw: DMA 内存管理",
    "AvbbcPhycMem": "libBizFw: 物理内存映射",
    "Backup_write": "libObj: Backup_write",
}

VOLATILE_SECTIONS = (".rel.dyn", ".rel.plt", ".rela.dyn", ".rela.plt")

# 给报告用的：A7R3 参考偏移（只做对照，不可直接用于 A7R4）
A7R3_REF = {
    "libObj.so": {"ioctl": 0x0121CAD0, "osal_rcv_msg_tmo": 0x0121C8C0, "osal_free_msg": 0x0121C7A8,
                  "osal_valloc": 0x0121C35C, "osal_snd_msg": 0x0121CA94, "getResID": 0x0121A5C0,
                  "RecDtor": 0x0121A51C, "PlayStillSingle": 0x0121B818, "SetString": 0x0121AA9C,
                  "Backup_read": 0x0121C0C0, "ParseRecCntInfoPinCommand": 0x0120615C},
    "viewUnified2.so": {"CmnViewSettingNode": 0x00A51C60, "CmnViewProcessDataMgr": 0x00A48B10,
                        "PAS_MenuListTab": 0x008BCB7C, "UserGetLayoutMode": 0x008CD0FC,
                        "GetDispType": 0x008CC9D4, "CmnViewSettingNode": 0x00A51C60},
    "libmpr.so": {"FeaCore": 0x00A0AF20, "SendCallback": 0x0050C675},
    "libBizFw.so": {"sndAsyncDataflowMsg": 0x00033A29, "AdfCh": 0x0003A9D1, "DmmCh": 0x00035BA9},
    "libInfraFsys.so": {"Fsys_GetMountDrives": 0x00017D71, "fsys_GetDriveInfoFromPath": 0x00016AF1,
                        "fsys_GetDeviceMutexId": 0x00016A11, "fsysDep_UnlockDevice": 0x00024F09,
                        "fsysDep_SetContext": 0x0002501D, "PrFILE_fsfirst": 0x0002033D,
                        "PrFILE_fsnext": 0x00020531, "pf2_fopen": 0x0002CB85, "pf2_fread": 0x0002CC31,
                        "pf2_fclose": 0x0002C9F9},
    "libInfraMediaCommon.so": {"tntfs_fopen": 0x0001AA89, "tntfs_fread": 0x0001AC6D, "tntfs_fclose": 0x0001ABB1},
}

HOST_PROFILE_HINTS = {
    # profile json path -> (library suffix, symbol keyword, prefer)
    ("host", "libdl", "dlopen_off"): ("libdl", "dlopen", "got_or_export"),
    ("host", "libdl", "dlerror_off"): ("libdl", "dlerror", "got_or_export"),
    ("sd_loader", "fsys", "get_mount_drives"): ("libInfraFsys", "Fsys_GetMountDrives", "export"),
    ("sd_loader", "fsys", "get_drv_from_path"): ("libInfraFsys", "fsys_GetDriveInfoFromPath", "export"),
    ("sd_loader", "fsys", "get_dev_mutex_id"): ("libInfraFsys", "fsys_GetDeviceMutexId", "export"),
    ("sd_loader", "fsys", "unlock_device"): ("libInfraFsys", "fsysDep_UnlockDevice", "export"),
    ("sd_loader", "fsys", "set_context"): ("libInfraFsys", "fsysDep_SetContext", "export"),
    ("sd_loader", "fsys", "prfile_fsfirst"): ("libInfraFsys", "PrFILE_fsfirst", "export"),
    ("sd_loader", "fsys", "prfile_fsnext"): ("libInfraFsys", "PrFILE_fsnext", "export"),
    ("sd_loader", "fsys", "pf2_fopen"): ("libInfraFsys", "pf2_fopen", "export"),
    ("sd_loader", "fsys", "pf2_fread"): ("libInfraFsys", "pf2_fread", "export"),
    ("sd_loader", "fsys", "pf2_fclose"): ("libInfraFsys", "pf2_fclose", "export"),
    ("sd_loader", "fsys", "tntfs_fopen_got"): ("libInfraFsys", "tntfs_fopen", "got"),
    ("sd_loader", "fsys", "tntfs_fread_got"): ("libInfraFsys", "tntfs_fread", "got"),
    ("sd_loader", "fsys", "tntfs_fclose_got"): ("libInfraFsys", "tntfs_fclose", "got"),
}
# tntfs fallback 也在 libInfraMediaCommon 里有一份直接导出的；在报告里都列出来。

SVG_SCAN_LIMIT = 4  # 报告里最多列出的 svc gadget 候选数


def hexs(v: int | None) -> str:
    return "-" if v is None else f"0x{v:08x}"


class LibInfo:
    def __init__(self, path: Path):
        self.path = path
        self.name = path.name
        self.size = path.stat().st_size
        data = path.read_bytes()
        self.sha256 = hashlib.sha256(data).hexdigest()
        self.load_bias = 0
        self.rx_vaddr = 0
        self.segments: list[tuple[int, int, int, int]] = []
        self.exports: dict[str, dict] = {}      # sym name -> {va, size, thumb, load_off, rx_off}
        self.imports: dict[str, list[dict]] = {}  # sym name -> [{r_offset, type, load_off, rx_off, section}]
        self.all_relocs = 0
        self.svc_candidates: list[dict] = []
        self.error: str | None = None
        self._parse()

    def load_off(self, va: int) -> int:
        return va - self.load_bias

    def rx_off(self, va: int) -> int:
        return va - self.rx_vaddr

    def _parse(self) -> None:
        try:
            with open(self.path, "rb") as fp:
                elf = ELFFile(fp)
                if elf.elfclass != 32 or not elf.little_endian or elf.header["e_machine"] not in (EM_ARM, "EM_ARM"):
                    self.error = f"not ARM32 little-endian ELF (class={elf.elfclass}, machine={elf.header['e_machine']})"
                    return
                segs = []
                for seg in elf.iter_segments():
                    if seg["p_type"] != "PT_LOAD":
                        continue
                    segs.append((seg["p_vaddr"], seg["p_memsz"], seg["p_filesz"], seg["p_flags"]))
                self.segments = segs
                if segs:
                    self.load_bias = min(v for v, _, _, _ in segs) & ~0xFFF
                    rx = [v for v, _, _, f in segs if f & 1]
                    self.rx_vaddr = (min(rx) & ~0xFFF) if rx else self.load_bias

                # dynamic symbols
                for secname in (".dynsym", ".symtab"):
                    sec = elf.get_section_by_name(secname)
                    if sec is None:
                        continue
                    for sym in sec.iter_symbols():
                        name = sym.name
                        if not name:
                            continue
                        shndx = sym["st_shndx"]
                        val = sym["st_value"]
                        if shndx != "SHN_UNDEF" and val != 0:
                            info = {
                                "va": val & ~1,
                                "size": sym["st_size"],
                                "thumb": bool(val & 1),
                                "load_off": self.load_off(val & ~1),
                                "rx_off": self.rx_off(val & ~1),
                                "table": secname,
                            }
                            # 导出符号优先保留 .dynsym 里那份
                            if name not in self.exports or secname == ".dynsym":
                                self.exports[name] = info

                # relocations -> GOT slots
                for sec in elf.iter_sections():
                    if not isinstance(sec, RelocationSection):
                        continue
                    symtab = elf.get_section(sec["sh_link"]) if sec["sh_link"] else None
                    for rel in sec.iter_relocations():
                        self.all_relocs += 1
                        r_off = rel["r_offset"]
                        rtype = rel["r_info_type"]
                        sym_name = ""
                        if symtab is not None and rel["r_info_sym"]:
                            try:
                                sym_name = symtab.get_symbol(rel["r_info_sym"]).name
                            except Exception:
                                sym_name = ""
                        entry = {
                            "r_offset": r_off,
                            "type": rtype,
                            "load_off": self.load_off(r_off),
                            "rx_off": self.rx_off(r_off),
                            "section": sec.name,
                        }
                        if sym_name:
                            self.imports.setdefault(sym_name, []).append(entry)

                # svc #0 scan in .text (for libc)
                text = elf.get_section_by_name(".text")
                if text is not None:
                    blob = text.data()
                    base = text["sh_addr"]
                    pat = b"\x00\x00\x00\xef"
                    pos = 0
                    while True:
                        i = blob.find(pat, pos)
                        if i < 0 or len(self.svc_candidates) >= 64:
                            break
                        if i % 4 == 0:
                            va = base + i
                            self.svc_candidates.append({
                                "va": va,
                                "load_off": self.load_off(va),
                                "rx_off": self.rx_off(va),
                            })
                        pos = i + 4
        except Exception as exc:  # noqa: BLE001
            self.error = f"{type(exc).__name__}: {exc}"


def match_imports(lib: LibInfo, keyword: str) -> list[tuple[str, dict]]:
    out = []
    kl = keyword.lower()
    for sym, slots in lib.imports.items():
        if kl in sym.lower():
            for s in slots:
                out.append((sym, s))
    return out


def match_exports(lib: LibInfo, keyword: str) -> list[tuple[str, dict]]:
    out = []
    kl = keyword.lower()
    for sym, info in lib.exports.items():
        if kl in sym.lower():
            out.append((sym, info))
    return out


def parse_maps(path: Path) -> list[dict]:
    rows = []
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        m = re.match(r"^([0-9a-f]+)-([0-9a-f]+)\s+(\S+)\s+([0-9a-f]+)\s+\S+\s+\d+\s*(.*)$", line)
        if not m:
            continue
        rows.append({
            "lo": int(m.group(1), 16), "hi": int(m.group(2), 16), "perm": m.group(3),
            "off": int(m.group(4), 16), "path": m.group(5).strip(),
        })
    return rows


def find_maps_base(rows: list[dict], suffix: str) -> int | None:
    """同 a7r3-toolkit deploy_ram.parse_map_rx_base：取 r-xp 映射起点。"""
    for r in rows:
        if r["perm"] == "r-xp" and r["path"].endswith(suffix):
            return r["lo"]
    return None


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--libs", type=Path, required=True, help="从相机抓下来的 /lib 目录")
    ap.add_argument("--profile", type=Path, default=None, help="待填的 profile（用于对比还缺哪些）")
    ap.add_argument("--maps", type=Path, default=None, help="probe_camera.py 保存的 /proc/<im.elf>/maps")
    ap.add_argument("--out", type=Path, default=ROOT / "build" / "analysis_report.md")
    ap.add_argument("--json", type=Path, default=ROOT / "build" / "analysis_candidates.json")
    args = ap.parse_args()

    files = sorted(p for p in args.libs.iterdir() if p.is_file() and (".so" in p.name or p.suffix == ".so"))
    if not files:
        print(f"[!] {args.libs} 里没有 .so 文件", file=sys.stderr)
        return 2

    libs = [LibInfo(p) for p in files]
    by_name = {l.name: l for l in libs}

    md: list[str] = []
    md.append("# A7R4 固件库静态分析报告")
    md.append("")
    md.append(f"- 输入目录: `{args.libs}`")
    md.append(f"- 文件数: {len(libs)}")
    md.append("- 约定: `va` = ELF 内虚拟地址偏移（等价于 load_base 相对偏移，与 a7r3-toolkit 的 `a7r3_mod_base()` 一致）；")
    md.append("  `rx` = 相对 r-xp 映射起点的偏移（与 deploy_ram 的 `parse_map_rx_base()` 一致）。")
    md.append("")

    # ---- 1. fingerprints
    md.append("## 1. 库指纹")
    md.append("")
    md.append("| 文件 | 大小 | sha256(16) | load_bias(vaddr) | r-x vaddr | PT_LOAD | 导出符号 | 重定位 | svc#0 |")
    md.append("|---|---:|---|---:|---:|---|---:|---:|---:|")
    for l in libs:
        if l.error:
            md.append(f"| {l.name} | {l.size} | {l.sha256[:16]} | - | - | - | - | - | {l.error} |")
            continue
        seg_txt = "; ".join(f"{hexs(v)}/{sz}/{'x' if f & 1 else '-'}{'w' if f & 2 else '-'}" for v, sz, _, f in l.segments)
        md.append(f"| {l.name} | {l.size} | {l.sha256[:16]} | {hexs(l.load_bias)} | {hexs(l.rx_vaddr)} | "
                  f"{seg_txt} | {len(l.exports)} | {l.all_relocs} | {len(l.svc_candidates)} |")
    md.append("")

    # ---- 2. keyword hits
    md.append("## 2. 关键词命中（GOT 槽位 / 导出符号）")
    md.append("")
    md.append("GOT 槽位优先于导出符号：运行期钩子/调用看 GOT；库内互调/真实函数地址看导出符号。")
    md.append("")
    for kw, hint in KEYWORD_HINTS.items():
        hits = []
        for l in libs:
            for sym, s in match_imports(l, kw):
                hits.append((l.name, "GOT", sym, s["load_off"], s["rx_off"], f"type={s['type']}"))
            for sym, info in match_exports(l, kw):
                hits.append((l.name, "EXP", sym, info["load_off"], info["rx_off"],
                             f"thumb={int(info['thumb'])} size={info['size']}"))
        if not hits:
            continue
        md.append(f"### `{kw}` — {hint}")
        md.append("")
        md.append("| 库 | 类型 | 符号 | load_base 偏移 | rx 偏移 | 备注 |")
        md.append("|---|---|---|---:|---:|---|")
        seen = set()
        for libname, kind, sym, loff, roff, note in hits[:30]:
            key = (libname, kind, sym, loff)
            if key in seen:
                continue
            seen.add(key)
            ref = A7R3_REF.get(libname, {}).get(kw)
            ref_txt = f" （A7R3 参考 {hexs(ref)}）" if ref is not None else ""
            md.append(f"| {libname} | {kind} | `{sym}` | {hexs(loff)} | {hexs(roff)} | {note}{ref_txt} |")
        if len(hits) > 30:
            md.append(f"| … | | 还有 {len(hits) - 30} 条命中，见 JSON | | | |")
        md.append("")

    # ---- 3. svc gadgets (libc)
    md.append("## 3. libc `svc #0` 候选（远程 syscall 跳板用）")
    md.append("")
    libc_like = [l for l in libs if l.name.startswith("libc")]
    if not libc_like:
        md.append("（没找到 libc-*.so）")
    for l in libc_like:
        md.append(f"### {l.name}")
        md.append("")
        if l.error:
            md.append(f"- 解析失败: {l.error}")
            continue
        syscall_sym = l.exports.get("syscall") or l.exports.get("__libc_syscall") or l.exports.get("__syscall")
        if syscall_sym:
            md.append(f"- 导出符号 `syscall`: load_base 偏移 **{hexs(syscall_sym['load_off'])}**, "
                      f"rx 偏移 **{hexs(syscall_sym['rx_off'])}** (thumb={int(syscall_sym['thumb'])})")
        syscand = [c for c in l.svc_candidates]
        md.append(f"- `.text` 中 4 字节对齐的 `svc #0` 指令字: 共 {len(syscand)} 个；前 {SVG_SCAN_LIMIT} 个候选：")
        for c in syscand[:SVG_SCAN_LIMIT]:
            md.append(f"  - load_base 偏移 {hexs(c['load_off'])} / rx 偏移 {hexs(c['rx_off'])} (va={hexs(c['va'])})")
        # 把 syscall 符号函数体里的 svc 标出来（最靠谱）
        if syscall_sym and syscall_sym["size"]:
            lo, hi = syscall_sym["va"], syscall_sym["va"] + syscall_sym["size"]
            inside = [c for c in syscand if lo <= c["va"] < hi]
            for c in inside:
                md.append(f"  - ★ `syscall` 函数体内的 svc: load_base 偏移 **{hexs(c['load_off'])}** / rx 偏移 **{hexs(c['rx_off'])}**")
        md.append("")

    # ---- 4. maps
    maps_rows = None
    if args.maps and args.maps.is_file():
        maps_rows = parse_maps(args.maps)
        md.append("## 4. im.elf 运行期映射（来自 maps）")
        md.append("")
        lib_paths = sorted({r["path"] for r in maps_rows if ".so" in r["path"]})
        md.append(f"- 映射到的 .so 共 {len(lib_paths)} 个：")
        for p in lib_paths:
            base = find_maps_base(maps_rows, "/" + p.rsplit("/", 1)[-1])
            md.append(f"  - `{p}` (r-xp 起点 {hexs(base)})")
        md.append("")
        md.append("### 自动核对：用 maps 里的 r-xp 起点 + 本次分析偏移，算出可直接填的绝对地址")
        md.append("")
        md.append("```")
        for path_key in ("host:libc:svc_off", "host:libdl:dlopen_off", "host:libdl:dlerror_off"):
            pass
        for suffix_key in ("libc", "libdl"):
            for l in libs:
                if suffix_key == "libc" and l.name.startswith("libc"):
                    base = find_maps_base(maps_rows, "/" + l.name)
                    sym = l.exports.get("syscall")
                    if base and sym:
                        md.append(f"libc r-xp base {hexs(base)}; syscall rx_off {hexs(sym['rx_off'])} -> va {hexs(base + sym['rx_off'])}")
                if suffix_key == "libdl" and l.name.startswith("libdl"):
                    for nm in ("dlopen", "dlerror", "dlsym"):
                        sym = l.exports.get(nm)
                        base = find_maps_base(maps_rows, "/" + l.name)
                        if base and sym:
                            md.append(f"libdl r-xp base {hexs(base)}; {nm} rx_off {hexs(sym['rx_off'])} (thumb={int(sym['thumb'])})")
        md.append("```")
        md.append("")

    # ---- 5. profile gaps
    if args.profile and args.profile.is_file():
        prof = json.loads(args.profile.read_text(encoding="utf-8"))
        md.append("## 5. profile 待填字段与自动候选")
        md.append("")
        md.append("| profile 字段 | 当前值 | 候选（自动；需人工确认后填） |")
        md.append("|---|---|---|")
        for path, (libkey, kw, prefer) in HOST_PROFILE_HINTS.items():
            cur = prof
            ok = True
            for k in path:
                if isinstance(cur, dict) and k in cur:
                    cur = cur[k]
                else:
                    ok = False
                    break
            cur_s = str(cur) if ok else "(missing)"
            cands = []
            for l in libs:
                if libkey.lower() not in l.name.lower():
                    continue
                for sym, s in match_imports(l, kw):
                    cands.append(f"GOT {sym} -> load {hexs(s['load_off'])} / rx {hexs(s['rx_off'])}")
                for sym, info in match_exports(l, kw):
                    cands.append(f"EXP {sym} -> load {hexs(info['load_off'])} / rx {hexs(info['rx_off'])} thumb={int(info['thumb'])}")
            uniq = list(dict.fromkeys(cands))[:6]
            md.append(f"| `{'.'.join(path)}` | {cur_s} | {'<br>'.join(uniq) if uniq else '（无命中，需手工在 Ghidra 里找）'} |")
        md.append("")
        # svc
        for l in libs:
            if l.name.startswith("libc"):
                sym = l.exports.get("syscall")
                c = next((c for c in l.svc_candidates if sym and sym["va"] <= c["va"] < sym["va"] + max(sym["size"], 1)), None)
                if c is None and l.svc_candidates:
                    c = l.svc_candidates[0]
                if c:
                    md.append(f"- `host.libc.svc_off` 候选（rx 偏移）: **{hexs(c['rx_off'])}**"
                              + ("（位于 syscall 导出函数体内）" if sym and sym["va"] <= c["va"] < sym["va"] + max(sym["size"], 1) else "（首个对齐 svc#0，建议人工确认）"))
        md.append("")

    # ---- JSON
    out_json = {
        "libs": [
            {
                "name": l.name, "size": l.size, "sha256": l.sha256, "error": l.error,
                "load_bias": l.load_bias, "rx_vaddr": l.rx_vaddr,
                "imports": {k: v for k, v in l.imports.items()},
                "exports": l.exports,
                "svc_candidates": l.svc_candidates[:16],
            }
            for l in libs
        ]
    }
    args.json.parent.mkdir(parents=True, exist_ok=True)
    args.json.write_text(json.dumps(out_json, ensure_ascii=False, indent=1), encoding="utf-8")

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text("\n".join(md) + "\n", encoding="utf-8")
    print(f"[+] report: {args.out}")
    print(f"[+] json:   {args.json}")
    for l in libs:
        if l.error:
            print(f"[!] {l.name}: {l.error}")
    print(f"[*] analyzed {len(libs)} libs, total relocs={sum(l.all_relocs for l in libs)}, "
          f"svc candidates={sum(len(l.svc_candidates) for l in libs)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())