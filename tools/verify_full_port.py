#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Self-assertion verification for the full A7R4A 1.11 port of A7R4-Addon (rev2/main).

Checks static inputs, adapted kernel module, generated sources, cross-compiled .so files,
and the adapted host toolkit. No device I/O, no script execution, no target execution.
Outputs:
  rev2/main/evidence/verify_full_port.json
  analysis/A7R4A_FW1.11_A7R4-Addon_full_port_verified_20261223.json
"""
from __future__ import annotations

import hashlib
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
MAIN = HERE.parent
WS = MAIN.parents[1]
AN = WS.parent
ROOT = AN.parent

KMOD = MAIN / "kmod"
KO = KMOD / "build" / "a7r4_fl4.ko"
KO_BLOB = KMOD / "a7r4_fl4_ko_blob.h"
KMOD_MAN = KMOD / "kmod_manifest.json"
OFF_FULL = MAIN / "evidence" / "offsets_addon_r4a_full.json"
EVID_FULL = MAIN / "evidence" / "full_offsets_evidence.json"
PORT = MAIN / "port"
PORT_MAN = PORT / "manifest.json"
BUILD_MAN = PORT / "build" / "build_manifest.json"
HOST = MAIN / "host"
HOST_MAN = HOST / "host_manifest.json"
AVCAM = AN / "a7r4a_extra_menu_v527_fw111_20261207" / "inputs" / "nflasha3" / "av-cam.bin"
BACKUP = ROOT / "sessions" / "ff01_backups" / "ff01_backup_ILCE-7RM4A_1.11_20261207_130609"
UPSTREAM = AN / "external_sources" / "a7r4-addon_20261223"
OUT_JSON = MAIN / "evidence" / "verify_full_port.json"
ROOT_JSON = AN / "A7R4A_FW1.11_A7R4-Addon_full_port_verified_20261223.json"


def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def sha_file(p: Path) -> str:
    return sha(p.read_bytes())


for p in (AN / "python_deps", AN / "a7v_fx2_lut_20261114" / "tools" / "deps"):
    if str(p) not in sys.path:
        sys.path.insert(0, str(p))
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
from elftools.elf.elffile import ELFFile
from elftools.elf.enums import ENUM_RELOC_TYPE_ARM

results = []
data = {}


def check(name: str, cond: bool, detail: str = ""):
    results.append({"name": name, "pass": bool(cond), "detail": detail})
    if not cond:
        print(f"[FAIL] {name}: {detail}")


def extract_bytes_header(text: str) -> bytes:
    if "g_dual_level_rec" in text:
        text = text.split("g_dual_level_rec", 1)[1]
    return bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})(?![0-9a-fA-F])", text))


def main() -> int:
    # ---------------- inputs ----------------
    avcam = AVCAM.read_bytes()
    check("inputs.r4a_avcam_sha", sha(avcam) == "44e0c17bde9477fca8e2b3b6c2b0c93f309491a78134a4ec230dceeecb9c49fa",
          f"{len(avcam)} bytes sha={sha(avcam)}")
    check("inputs.r4a_avcam_header", len(avcam) == 17561044 and avcam[4:8] == b"ORIL" and avcam[:48].hex() ==
          "0a0000ea4f52494c0400000044605c6358605c63b4605c6368605c6378605c6388605c6398605c639c605c63a0605c63",
          "ORIL header/base 0x635c6000")
    man = json.loads((BACKUP / "manifest.json").read_text(encoding="utf-8"))
    check("inputs.backup_identity", man["identity"]["model"] == "ILCE-7RM4A" and man["identity"]["firmware"] == "1.11",
          f"{man['identity']}")
    check("inputs.nflasha15_manifest", any(p["file"] == "nflasha15.bin" and p["status"] == "ok"
                                           and p["bytes"] == 314572800 for p in man["partitions"]), "nflasha15 300MiB record")
    in_ev = json.loads((WS / "evidence" / "inputs_111.json").read_text(encoding="utf-8"))
    for rel in ("usr/lib/libObj.so", "usr/lib/viewUnified2.so", "usr/lib/libInfraFsys.so",
                "usr/lib/libInfraMediaCommon.so", "usr/lib/libmpr.so", "usr/lib/libmprctrl.so",
                "usr/lib/viewUnified7.so", "rootfs/lib/libc-2.11.2.so", "rootfs/lib/libdl-2.11.2.so"):
        key = rel if rel.startswith("rootfs/") else rel
        # inputs_111.json uses keys usr:/lib/... and rootfs:/lib/...
        if key.startswith("usr/"):
            evkey = "usr:/" + key[len("usr/"):]
        else:
            evkey = "rootfs:/" + key[len("rootfs/"):]
        ok = evkey in in_ev["files"] and sha_file(WS / "inputs" / "r4a_111" / rel) == in_ev["files"][evkey]["sha256"]
        check(f"inputs.lib_{rel}", ok, evkey)

    # ---------------- offsets table ----------------
    off = json.loads(OFF_FULL.read_text(encoding="utf-8"))
    evid = json.loads(EVID_FULL.read_text(encoding="utf-8"))
    ents = off["entries"]
    check("offsets.total_418", len(ents) == 418, str(len(ents)))
    check("offsets.no_fail_closed", all(v["verdict"] != "FAIL_CLOSED" for v in ents.values())
          and all(v["r4a"] is not None for v in ents.values()), str(off["counts"]))
    check("offsets.counts", off["counts"] == {"CONST_KEEP": 235, "FIX": 100, "CARRY_R4": 6,
                                              "STRUCT_OK": 72, "CROSS_VERIFIED": 2, "CROSS_CHECK_UNUSED": 3},
          str(off["counts"]))
    check("offsets.unresolved_empty", off["unresolved"] == [], str(off["unresolved"]))
    want_defs = {"COORD_VA": 0x63DEDAFC, "GRID_VA": 0x63DF1654, "PGAMMA_VA": 0x63E1D36A,
                 "GAMMA_SITE_VA": 0x63E2AC4C, "GAMMA_CAVE_VA": 0x639C00D0, "GAMMA_APPLY_R4": 0x63C36195,
                 "FB_UNIT_TYPE_FLIP": 0x0004092E, "FB_FALLBACK_FLIP_A": 0x22A87000,
                 "FB_FALLBACK_FLIP_B": 0x22B1D000, "A7R3_PA_RENDER": 0x202E0200,
                 "A7R3_PA_FLIP_A": 0x23A80000, "A7R3_PA_FLIP_B": 0x23B16000}
    for k, v in want_defs.items():
        check(f"offsets.{k}", ents[k]["r4a"] == v, f"{ents[k]['r4a']:#x} verdict={ents[k]['verdict']}")
    inl = off["inline"]
    check("offsets.inline_85_resolved", len(inl) == 85 and all(
        (r.get("new") is not None) if "old" in r else (r.get("new_slot") is not None and r.get("new_real") is not None)
        for r in inl), str(len(inl)))
    fe = off.get("full_port_evidence", {})
    sup = fe.get("inline_supplement", {})
    check("offsets.inline_supplement_6_rows", sup.get("rows_added") == 6 and
          sup.get("total_inline_rows") == 85 and sup.get("files") == ["src/entries/a7r4_stage1.c", "src/entries/a7r4_stage2.c"],
          str(sup))
    check("offsets.uxc_equal_evidence", fe.get("viewStlrec", {}).get("r4_equal") is True,
          str(fe.get("viewStlrec")))
    check("offsets.libobj_table_equal_evidence", fe.get("libObj_display_table", {}).get("equal") is True,
          str(fe.get("libObj_display_table")))
    check("evidence.override_count", len(evid.get("overrides", {})) == 12, str(len(evid.get("overrides", {}))))

    # ---------------- kernel module ----------------
    km = json.loads(KMOD_MAN.read_text(encoding="utf-8"))
    ko = KO.read_bytes()
    check("kmod.ko_manifest_hash", sha(ko) == km["ko"]["sha256"] and len(ko) == km["ko"]["bytes"] == 20520,
          f"{len(ko)} {sha(ko)}")
    check("kmod.hook_values", km["hooks"] == {
        "COORD_VA": "0x63dedafc", "GRID_VA": "0x63df1654", "PGAMMA_VA": "0x63e1d36a",
        "GAMMA_SITE_VA": "0x63e2ac4c", "GAMMA_CAVE_VA": "0x639c00d0", "GAMMA_APPLY_R4": "0x63c36195"},
        str(km["hooks"]))
    # fingerprints + disassembly in R4A av-cam
    fps = {"COORD": (0x63DEDAFC, "23f506fa2846214600f0bdfb"),
           "GRID": (0x63DF1654, "38b50c46054650b101f19901"),
           "PGAMMA": (0x63E1D36A, "21464ff4c072c7f8240407f51f70"),
           "GAMMA_SITE": (0x63E2AC4C, "0bf6a2ba"),
           "GAMMA_CAVE": (0x639C00D0, "00" * 12)}
    for nm, (va, hx) in fps.items():
        offv = va - 0x635C6000
        got = avcam[offv:offv + len(bytes.fromhex(hx))].hex()
        check(f"kmod.fingerprint.{nm}", got == hx, f"va={va:#x} got={got}")
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

    def dis(va, n, patched=None):
        o = va - 0x635C6000
        blob = avcam[o:o + n]
        if patched is not None:
            blob = patched + blob[len(patched):]
        return list(md.disasm(blob, va))

    ins = dis(0x63DEDAFC, 12)
    check("kmod.disasm.coord_call_order", len(ins) == 4 and
          (ins[0].mnemonic, ins[0].op_str) == ("bl", "#0x63b10f0c") and
          (ins[1].mnemonic, ins[1].op_str) == ("mov", "r0, r5") and
          (ins[2].mnemonic, ins[2].op_str) == ("mov", "r1, r4") and
          (ins[3].mnemonic, ins[3].op_str) == ("bl", "#0x63dee282"),
          [i.mnemonic + " " + i.op_str for i in ins])
    ins = dis(0x63E2AC4C, 4)
    check("kmod.disasm.photo_gamma_tail", len(ins) == 1 and ins[0].mnemonic == "b.w" and ins[0].op_str == "#0x63c36194",
          ins[0].mnemonic + " " + ins[0].op_str if ins else "none")
    # patched gamma site must branch to cave 0x639c00d0
    patch = bytes.fromhex("95f740b2")
    ins = dis(0x63E2AC4C, 4, patched=patch)
    check("kmod.patch.gamma_site_to_cave", len(ins) == 1 and ins[0].mnemonic == "b.w" and
          ins[0].op_str == "#0x639c00d0", ins[0].mnemonic + " " + ins[0].op_str if ins else "none")
    # R4A cave structural conditions
    pre = dis(0x639C00CC, 4)
    post = dis(0x639C00E0, 8)
    check("kmod.cave_context", len(pre) == 1 and pre[0].mnemonic == "b.w" and
          post[0].mnemonic == "ldr" and post[1].mnemonic == "push",
          f"pre={pre[0].mnemonic if pre else None} post={[p.mnemonic for p in post[:2]]}")
    # ELF metadata/relocations
    f = ELFFile(__import__("io").BytesIO(ko))
    check("kmod.elf_identity", f.header["e_type"] == "ET_REL" and f.header["e_machine"] == "EM_ARM"
          and f.elfclass == 32 and f.little_endian, str(f.header))
    arm_names = {v: k for k, v in ENUM_RELOC_TYPE_ARM.items()}
    rels, und = set(), set()
    for sec in f.iter_sections():
        if sec.name.startswith(".rel"):
            for r in sec.iter_relocations():
                rels.add(arm_names.get(r.entry["r_info_type"], str(r.entry["r_info_type"])))
    symtab = f.get_section_by_name(".symtab")
    for s in symtab.iter_symbols():
        if s["st_shndx"] == "SHN_UNDEF" and s.name:
            und.add(s.name)
    check("kmod.elf_relocs", rels <= {"R_ARM_ABS32", "R_ARM_CALL", "R_ARM_JUMP24", "R_ARM_V4BX"},
          str(sorted(rels)))
    check("kmod.elf_undef", und <= {"kallsyms_lookup_name", "printk", "stop_machine", "on_each_cpu"},
          str(sorted(und)))
    mod = f.get_section_by_name(".gnu.linkonce.this_module")
    check("kmod.this_module", mod is not None and mod["sh_size"] == 0x13C and
          mod.data()[12:].split(b"\0", 1)[0] == b"a7r4_fl4h" and
          b"vermagic=3.0.27_nl-rt106+ SMP preempt mod_unload ARMv7 " in f.get_section_by_name(".modinfo").data(),
          "size 0x13c / name a7r4_fl4h / vermagic")
    # blob header equals ko bytes
    blob_header = KO_BLOB.read_text(encoding="utf-8")
    blob_bytes = extract_bytes_header(blob_header)
    check("kmod.blob_matches_ko", blob_bytes == ko, f"{len(blob_bytes)} vs {len(ko)}")
    # source transformation markers
    fl4 = (KMOD / "src" / "a7r4_fl4.c").read_text(encoding="utf-8")
    stub = (KMOD / "src" / "a7r4_fl4_stub.c").read_text(encoding="utf-8")
    for s in ("0x63dedafcu", "0x63df1654u", "0x63e1d36au", "0x63e2ac4cu", "0x639c00d0u",
              "0xbaa2f60bu", "0xb240f795u", "0x23, 0xf5, 0x06, 0xfa"):
        check(f"kmod.src.fl4_contains_{s[:10]}", s in fl4, "")
    for s in ("0x63c36195u", "=0x63b10f0d", "=0x63dee283", "=0x63b133e9", "=0x63e1d37d"):
        check(f"kmod.src.stub_contains_{s}", s in stub, "")
    for s in ("0x63c2328d", "0x63b001a5", "0x63dd7327", "0x63b02681", "0x63e068df"):
        check(f"kmod.src.stub_no_old_{s}", s not in stub, "")

    # ---------------- generated port source ----------------
    pm = json.loads(PORT_MAN.read_text(encoding="utf-8"))
    check("port.manifest_failures", pm["failures"] == [], str(pm["failures"]))
    check("port.manifest_counts", pm["rewrite_counts"]["guards"] == 0 and
          pm["rewrite_counts"]["defines"] == 157 and pm["rewrite_counts"]["inline"] == 142,
          str(pm["rewrite_counts"]))
    check("port.manifest_files", len(pm["files"]) == 39, str(len(pm["files"])))
    for rec in pm["files"]:
        fp = PORT / rec["path"]
        if not (fp.is_file() and sha_file(fp) == rec["sha256"] and fp.stat().st_size == rec["bytes"]):
            check(f"port.file_hash.{rec['path']}", False, str(fp))
    check("port.file_hashes_all", all((PORT / r["path"]).is_file() and sha_file(PORT / r["path"]) == r["sha256"]
                                      for r in pm["files"]), f"{len(pm['files'])} files")
    port_src = PORT / "src"
    forbidden = ("A7R4A_PORT", "FAIL_CLOSED", "A7R4A_KMOD_DISABLED", "A7R4A_LUT_DISABLED",
                 "A7R4A_DUAL_HUD_DISABLED", "A7R4A_FBPROBE_DISABLED")
    bad = []
    for fp in port_src.rglob("*"):
        if fp.is_file():
            t = fp.read_bytes()
            for x in forbidden:
                if x.encode() in t:
                    bad.append((str(fp), x))
    check("port.no_fail_closed_markers", not bad, str(bad[:5]))
    # SYSSND self-check rows must use R4A slot/real literals in both stages
    stale_syssnd = ("0x1364458", "0x2a2e25", "0x1364478", "0x2a2d09", "0x136447c", "0x2a2b59")
    fresh_syssnd = [
        ('SYSSND_STOP', '0x0137d4d0', '0x0030ee8d'),
        ('SYSSND_RESUME', '0x0137d4f0', '0x0030ed71'),
        ('SYSSND_SUSPEND', '0x0137d4f4', '0x0030ebc1'),
    ]
    for st in ("stage1", "stage2"):
        txt = (port_src / "entries" / f"a7r4_{st}.c").read_text(encoding="utf-8")
        check(f"port.{st}.syssnd_no_stale_r4", not any(tok in txt for tok in stale_syssnd),
              str([tok for tok in stale_syssnd if tok in txt]))
        for label, slot, real in fresh_syssnd:
            pat = r'"%s"\s*,\s*%s,\s*%s' % (label, slot, real)
            check(f"port.{st}.{label}_r4a", re.search(pat, txt) is not None,
                  f"want row {label} {slot}, {real}")
    # dual HUD payload identical to upstream (normalized newline)
    up_payload = (UPSTREAM / "addon" / "src" / "modules" / "a7r4_dual_hud_payload.h").read_text(encoding="utf-8")
    new_payload = (port_src / "modules" / "a7r4_dual_hud_payload.h").read_text(encoding="utf-8")
    norm = lambda s: s.replace("\r\n", "\n").replace("\r", "\n")
    check("port.dual_payload_identical", norm(up_payload) == norm(new_payload) and
          len(extract_bytes_header(new_payload)) == 2730,
          f"len={len(extract_bytes_header(new_payload))}")
    # dual hud + fb defines were resolved
    hud = (port_src / "modules" / "a7r4_dual_hud.c").read_text(encoding="utf-8")
    for s in ("0x013b0fe0", "0x013b0f3c", "0x0086dae1", "0x0086dad3", "0x005f656e",
              "0x00a6abd8", "0x00408901", "0x009f26cc", "0x00199f95", "0x00215064",
              "0x02008029u", "0xc96d8ddcu", "0xd1153927u", "0x984516c0u"):
        check(f"port.dual_hud_define_{s}", s in hud, "")
    fb = (port_src / "modules" / "a7r4_fb.c").read_text(encoding="utf-8")
    for s in ("0x013b35d0", "0x0004092e", "0x22a87000", "0x22b1d000"):
        check(f"port.fb_define_{s}", s in fb, "")
    check("port.fbprobe_ioctl_got", "0x013b35d0" in (port_src / "modules" / "a7r4_fbprobe.c").read_text(encoding="utf-8"), "")
    # port blob equals kmod blob
    check("port.blob_matches_kmod", (port_src / "modules" / "a7r4_fl4_ko_blob.h").read_bytes() == KO_BLOB.read_bytes()
          == KO_BLOB.read_bytes(), "")
    # dual hud resource equality from backup uxc (fresh read)
    sys.path.insert(0, str(ROOT / "ILCE-9_Slog_Project" / "src"))
    from a9tool.ext2 import Ext2Image
    uxc = Ext2Image((BACKUP / "nflasha15.bin").read_bytes()).read_file("/share/app/viewStlrec.uxc")
    uxc_r4 = (AN / "a7rm4_v120" / "firmware.tar_unpacked" / "0700_part_image" / "dev" / "nflasha15_unpacked"
              / "share" / "app" / "viewStlrec.uxc").read_bytes()
    check("port.uxc_r4a_equals_r4", uxc == uxc_r4 and sha(uxc) == "a62041d8f252b40d0a1576be3947e160b145942f1ad3db2bc3571ff4f306b9c2",
          f"{len(uxc)} {sha(uxc)}")

    # ---------------- builds ----------------
    bm = json.loads(BUILD_MAN.read_text(encoding="utf-8"))
    for st in ("stage1", "stage2"):
        rec = bm["builds"][st]
        so = PORT / "build" / f"addon_a7r4a_{st}.so"
        d = so.read_bytes()
        check(f"build.{st}.manifest_hash", sha(d) == rec["sha256"] and len(d) == rec["bytes"], f"{len(d)} {sha(d)}")
        check(f"build.{st}.ok", rec["ok"] is True and all(rec["checks"].values()), str(rec["checks"]))
        check(f"build.{st}.no_markers", all(v == 0 for v in rec["fail_closed_markers"].values()),
              str(rec["fail_closed_markers"]))
        for m in (b"A7R4A_KMOD_DISABLED", b"A7R4A_LUT_DISABLED", b"A7R4A_DUAL_HUD_DISABLED",
                  b"A7R4A_FBPROBE_DISABLED", b"A7R4A_PORT"):
            check(f"build.{st}.absent_{m.decode()}", m not in d, "")
        check(f"build.{st}.elf_class", d[:4] == b"\x7fELF" and d[4] == 1 and d[5] == 1 and
              int.from_bytes(d[16:18], "little") == 3 and int.from_bytes(d[18:20], "little") == 40,
              "ELF32 LE ET_DYN ARM")
    s1 = (PORT / "build" / "addon_a7r4a_stage1.so").read_bytes()
    s2 = (PORT / "build" / "addon_a7r4a_stage2.so").read_bytes()
    check("build.stage2_contains_ko", s2.find(ko) != -1, "embedded FL4.KO bytes present")
    check("build.stage2_contains_payload", s2.find(extract_bytes_header(new_payload)) != -1, "dual HUD payload present")
    check("build.stage2_contains_module_name", b"a7r4_fl4h" in s2, "module name string present")
    check("build.stage1_differs", sha(s1) == bm["builds"]["stage1"]["sha256"] and
          sha(s1) != "b9fdaa6a4fb2880ae379afa24e54855b4a25aaf26804765943504b2262199f37", "")

    # ---------------- host tree ----------------
    hm = json.loads(HOST_MAN.read_text(encoding="utf-8"))
    check("host.target", hm["target"].startswith("ILCE-7RM4A FW 1.11"), hm["target"])
    check("host.profile_hash", sha_file(HOST / hm["profile"]["path"]) == hm["profile"]["sha256"], "")
    prof = json.loads((HOST / hm["profile"]["path"]).read_text(encoding="utf-8"))
    check("host.profile_identity", prof["model"] == "ILCE-7RM4A" and prof["model_match"] == "ILCE-7RM4A"
          and prof["firmware"] == "1.11" and prof["verified"] is True, str(prof.get("model")))
    check("host.profile_host", prof["host"]["libc"]["svc_off"] == "0x00024F78" and
          prof["host"]["libdl"]["dlopen_off"] == "0x00000BB1" and
          prof["host"]["libdl"]["dlerror_off"] == "0x00000DED", str(prof["host"]))
    exp_fsys = {"get_drv_from_path": "0x00017199", "get_dev_mutex_id": "0x000170B9",
                "unlock_device": "0x000267C1", "set_context": "0x0002690D",
                "get_mount_drives": "0x000187DD", "prfile_fsfirst": "0x000219B9",
                "prfile_fsnext": "0x00021BAD", "pf2_fopen": "0x0002E98D",
                "pf2_fread": "0x0002EA39", "pf2_fclose": "0x0002E801",
                "tntfs_fopen_got": "0x0006DCE8", "tntfs_fread_got": "0x0006DF14",
                "tntfs_fclose_got": "0x0006DE38"}
    fs = prof["sd_loader"]["fsys"]
    check("host.profile_fsys", all(fs.get(k) == v for k, v in exp_fsys.items()),
          str({k: fs.get(k) for k in exp_fsys}))
    for k, v in prof["fixtures"]["lib_sha256"].items():
        # locate actual input file by basename
        matches = [p for p in (WS / "inputs" / "r4a_111").rglob(k) if p.is_file()]
        check(f"host.fixture_{k}", len(matches) == 1 and sha_file(matches[0]) == v, str(matches))
    for rec in hm["built_artifacts"]:
        fp = MAIN / rec["dst"]
        check(f"host.built_{rec['dst']}", fp.is_file() and sha_file(fp) == rec["sha256"] and fp.stat().st_size == rec["bytes"],
              rec["dst"])
    for rec in hm["adapted_text_files"]:
        fp = HOST / rec["file"]
        check(f"host.adapted_{rec['file']}", fp.is_file() and sha_file(fp) == rec["dest_sha256"], rec["file"])
    for rec in hm["copied_files"]:
        fp = MAIN / rec["dst"]
        check(f"host.copied_{rec['dst']}", fp.is_file() and sha_file(fp) == rec["sha256"], rec["dst"])
    cam = (HOST / "toolkit" / "tools" / "camera_link.py").read_text(encoding="utf-8")
    check("host.camera_model_fallback", "_read_build_id_via_terminal" in cam and
          "_BUILD_MODEL_PREFIX" in cam and "/version.txt" in cam and "_REPO_VENDOR_DIRS" in cam, "")
    rkp = (HOST / "toolkit" / "tools" / "remote_key_probe.py").read_text(encoding="utf-8")
    check("host.remote_probe_no_guard", "A7R4A_REMOTE_EXPERIMENTAL" not in rkp and
          "KEY_S1 = 0x1A00000E" in rkp and "KEY_S2 = 0x1A00000F" in rkp, "")
    check("host.no_remote_guard_anywhere", all(
        "A7R4A_REMOTE_EXPERIMENTAL" not in p.read_text(encoding="utf-8", errors="replace")
        for p in HOST.rglob("*") if p.is_file()), "")
    # compile all host python files in memory (no pyc writes)
    py_count, py_err = 0, []
    for p in HOST.rglob("*.py"):
        py_count += 1
        try:
            src = p.read_bytes().decode("utf-8-sig")
            compile(src, str(p), "exec")
        except Exception as exc:
            py_err.append((str(p), str(exc)))
    check("host.python_syntax", not py_err, f"compiled={py_count} errors={py_err[:3]}")
    check("host.manifest_profile_only", hm["unsupported_tools"] and
          all("remote_key_probe" not in x.get("tool", "") for x in hm["unsupported_tools"]),
          str(hm["unsupported_tools"]))
    check("host.a7r4a_script", (HOST / "a7r4a.sh").is_file() and "a7r4a.sh" in (HOST / "a7r4a.sh").read_text(encoding="utf-8"), "")

    # ---------------- summary/output ----------------
    ok = all(r["pass"] for r in results)
    summary = {"scope": "OFFLINE_STATIC_ONLY_NO_DEVICE_IO", "generated_by": str(Path(__file__).resolve()),
               "ok": ok, "pass": sum(1 for r in results if r["pass"]),
               "fail": sum(1 for r in results if not r["pass"]), "checks": results,
               "artifacts": {
                   "r4a_avcam_sha256": sha(avcam),
                   "ko": {"bytes": len(ko), "sha256": sha(ko)},
                   "stage1": {"bytes": len(s1), "sha256": sha(s1)},
                   "stage2": {"bytes": len(s2), "sha256": sha(s2)},
                   "profile_sha256": hm["profile"]["sha256"],
               }}
    for p in (OUT_JSON, ROOT_JSON):
        if p.exists():
            raise SystemExit(f"refusing to overwrite existing verification result: {p}")
    for p in (OUT_JSON, ROOT_JSON):
        p.parent.mkdir(parents=True, exist_ok=True)
        with open(p, "x", encoding="utf-8") as fh:
            json.dump(summary, fh, ensure_ascii=False, indent=1)
    print(f"PASS={summary['pass']} FAIL={summary['fail']} ok={ok}")
    if not ok:
        for r in results:
            if not r["pass"]:
                print("  FAILED:", r["name"], r["detail"])
    print("wrote", OUT_JSON)
    print("wrote", ROOT_JSON)
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
