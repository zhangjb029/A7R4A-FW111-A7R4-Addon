#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Derive the full (no fail-closed) A7R4A 1.11 offset table from the prior static pass.

Inputs (read-only):
  - evidence/offsets_addon_r4a.json (prior 418-define + 79-inline pass)
  - upstream addon/src (read-only; for completing the inline self-check table)
  - R4/R4A av-cam.bin, libObj.so, viewStlrec.uxc
Outputs:
  - rev2/main/evidence/offsets_addon_r4a_full.json
  - rev2/main/evidence/full_offsets_evidence.json (input hashes + cross-checks)
"""
from __future__ import annotations

import hashlib
import io
import json
import re
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
MAIN = HERE.parent
WS = MAIN.parent.parent
ANALYSIS = WS.parent

BASE_OFFSETS = WS / "evidence" / "offsets_addon_r4a.json"
OUT = MAIN / "evidence" / "offsets_addon_r4a_full.json"
EVID = MAIN / "evidence" / "full_offsets_evidence.json"

AVCAM_R4 = ANALYSIS / "a7rm4_v120" / "firmware.tar_unpacked" / "0700_part_image" / "dev" / "nflasha3_unpacked" / "av-cam.bin"
AVCAM_R4A = ANALYSIS / "a7r4a_extra_menu_v527_fw111_20261207" / "inputs" / "nflasha3" / "av-cam.bin"
LIBOBJ_R4 = ANALYSIS / "a7rm4_v120" / "firmware.tar_unpacked" / "0700_part_image" / "dev" / "nflasha15_unpacked" / "lib" / "libObj.so"
LIBOBJ_R4A = WS / "inputs" / "r4a_111" / "usr" / "lib" / "libObj.so"
BACKUP = ANALYSIS.parent / "sessions" / "ff01_backups" / "ff01_backup_ILCE-7RM4A_1.11_20261207_130609"
UXC_R4 = ANALYSIS / "a7rm4_v120" / "firmware.tar_unpacked" / "0700_part_image" / "dev" / "nflasha15_unpacked" / "share" / "app" / "viewStlrec.uxc"

BASE_AVCAM = 0x635C6000


def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def sha_file(p: Path) -> str:
    return sha(p.read_bytes())


def main() -> int:
    if OUT.exists():
        raise SystemExit(f"refusing: output exists: {OUT}")
    if not BASE_OFFSETS.is_file():
        raise SystemExit(f"missing prior offsets: {BASE_OFFSETS}")
    off = json.loads(BASE_OFFSETS.read_text(encoding="utf-8"))
    entries = off["entries"]
    if len(entries) != 418:
        raise SystemExit(f"unexpected define count: {len(entries)}")

    avcam = AVCAM_R4A.read_bytes()
    avcam_r4 = AVCAM_R4.read_bytes()
    assert sha(avcam) == "44e0c17bde9477fca8e2b3b6c2b0c93f309491a78134a4ec230dceeecb9c49fa"
    assert avcam[:48] == avcam_r4[:48] and avcam[4:8] == b"ORIL"

    def at_va(b: bytes, va: int, n: int) -> bytes:
        return b[va - BASE_AVCAM: va - BASE_AVCAM + n]

    checks = {}
    # 1. deterministic hook-site fingerprints in R4A av-cam
    fingerprints = {
        "COORD_VA": (0x63DEDAFC, "23f506fa2846214600f0bdfb"),
        "GRID_VA": (0x63DF1654, "38b50c46054650b101f19901"),
        "PGAMMA_VA": (0x63E1D36A, "21464ff4c072c7f8240407f51f70"),
        "GAMMA_SITE_VA": (0x63E2AC4C, "0bf6a2ba"),
        "GAMMA_CAVE_VA": (0x639C00D0, "00" * 12),
    }
    for name, (va, want) in fingerprints.items():
        got = at_va(avcam, va, len(bytes.fromhex(want))).hex()
        assert got == want, f"{name} fingerprint mismatch at {va:#x}: {got} != {want}"
        checks[name] = {"va": f"{va:#x}", "bytes": want}

    # 2. disassemble hook sites and callees (capstone)
    for p in (ANALYSIS / "python_deps",):
        if str(p) not in sys.path:
            sys.path.insert(0, str(p))
    from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

    def dis(va: int, n: int, data=None):
        d = avcam if data is None else data
        return list(md.disasm(at_va(d, va, n), va))

    ins = dis(0x63DEDAFC, 12)
    assert [i.mnemonic + " " + i.op_str for i in ins[:4]] == [
        "bl #0x63b10f0c", "mov r0, r5", "mov r1, r4", "bl #0x63dee282"]
    # R4 wrapper 0x63dd70e8 tail calls: matrix callee, local setsite helper, final wrapper helper
    r4_ins = list(md.disasm(at_va(avcam_r4, 0x63dd70e8, 0x40), 0x63dd70e8))
    # R4 0x63b001a4 vs R4A 0x63b10f0c: same first 16 instructions modulo pc-relative branch targets
    def norm(insns):
        out = []
        for x in insns[:16]:
            op = x.op_str
            if (x.mnemonic.startswith("b") or x.mnemonic in ("cbz", "cbnz")) and op.startswith("#0x"):
                op = "#TARGET"
            out.append((x.mnemonic, op))
        return out
    assert norm(dis(0x63b001a4, 64, avcam_r4)) == norm(dis(0x63B10F0C, 64, avcam)), "matrix callee mismatch"
    assert norm(dis(0x63dd7326, 40, avcam_r4)) == norm(dis(0x63DEE282, 40, avcam)), "F callee mismatch"
    assert norm(dis(0x63b02680, 60, avcam_r4)) == norm(dis(0x63B133E8, 60, avcam)), "G callee mismatch"
    # R4A inner gamma_apply
    ins = dis(0x63C36194, 16)
    assert ins and ins[0].mnemonic == "push"
    assert at_va(avcam, 0x63C36194, 10) == at_va(avcam_r4, 0x63C2328C, 10)
    # R4A photo gamma site is b.w -> inner gamma_apply
    ins = dis(0x63E2AC4C, 4)
    assert len(ins) == 1 and ins[0].mnemonic == "b.w" and ins[0].op_str == "#0x63c36194"
    # cave padding: previous function tail is unconditional b.w, next bytes are a function start
    pre = dis(0x639C00CC, 4)
    post = dis(0x639C00E0, 8)
    assert len(pre) == 1 and pre[0].mnemonic == "b.w"
    assert post[0].mnemonic == "ldr" and post[1].mnemonic == "push"
    checks["structure"] = {
        "coord": "0x63dedafc: bl 0x63b10f0c; mov r0,r5; mov r1,r4; bl 0x63dee282",
        "gamma_site": "0x63e2ac4c: b.w 0x63c36194 (inner gamma_apply R4A)",
        "gamma_cave": "0x639c00d0: 16-byte zero gap between b.w at 0x639c00cc and prologue at 0x639c00e0",
    }

    # 3. dual-HUD resource equality (R4A viewStlrec.uxc read via ext2 from backup nflasha15)
    sys.path.insert(0, str(ANALYSIS / "a7v_fx2_lut_20261114" / "tools" / "deps"))
    sys.path.insert(0, str(ANALYSIS.parent / "ILCE-9_Slog_Project" / "src"))
    from a9tool.ext2 import Ext2Image
    nf15 = BACKUP / "nflasha15.bin"
    uxc_r4a = Ext2Image(nf15.read_bytes()).read_file("/share/app/viewStlrec.uxc")
    uxc_r4 = UXC_R4.read_bytes()
    assert uxc_r4a == uxc_r4, "viewStlrec.uxc differs"
    checks["viewStlrec"] = {"bytes": len(uxc_r4a), "sha256": sha(uxc_r4a), "r4_equal": True,
                            "path": "/share/app/viewStlrec.uxc"}

    # 4. libObj display parameter table (9 entries x 40 bytes) equality at its relocated offset
    l4 = LIBOBJ_R4.read_bytes()
    l4a = LIBOBJ_R4A.read_bytes()
    p = (0x4092E).to_bytes(4, "little")
    o4 = l4.find(p)
    oa = l4a.find(p)
    assert o4 > 0 and oa > 0
    assert l4[o4:o4 + 0x28 * 9] == l4a[oa:oa + 0x28 * 9]
    checks["libObj_display_table"] = {"r4_offset": f"{o4:#x}", "r4a_offset": f"{oa:#x}",
                                      "span": 0x28 * 9, "equal": True}

    # 5. apply updates for the 12 previously fail-closed defines
    overrides = {
        "COORD_VA": (0x63DEDAFC, "FIX", "R4A av-cam wrapper 0x63dedad6 block at 0x63dedafc; decodes bl 0x63b10f0c + mov/mov + bl 0x63dee282; callees match R4 roles"),
        "GRID_VA": (0x63DF1654, "FIX", "R4A av-cam exact 12-byte fingerprint match (same bytes as R4 0x63dda724; only subsequent thunk differs)"),
        "PGAMMA_VA": (0x63E1D36A, "FIX", "R4A av-cam exact 14-byte fingerprint match (same bytes as R4 0x63e068cc; preview continues after blx at 0x63e1d378 -> 0x63e1d37c)"),
        "GAMMA_SITE_VA": (0x63E2AC4C, "FIX", "R4A av-cam function tail b.w 0x63c36194; original bytes 0bf6a2ba; inner gamma_apply 0x63c36194 matches R4 0x63c2328c prologue"),
        "GAMMA_CAVE_VA": (0x639C00D0, "FIX", "12 zero bytes in 16-byte .text alignment gap; preceded by unconditional b.w at 0x639c00cc and followed by next function at 0x639c00e0"),
        "GAMMA_APPLY_R4": (0x63C36195, "FIX", "R4A inner gamma_apply 0x63c36194 | Thumb bit; same prologue/args as R4 0x63c2328d"),
        "FB_UNIT_TYPE_FLIP": (0x0004092E, "CARRY_R4", "R4 baseline constant carried; /proc/udm/dmm_units dynamic parser preferred; R4A dmm.ko present and libObj display table equal; runtime unit list not observed"),
        "FB_FALLBACK_FLIP_A": (0x22A87000, "CARRY_R4", "R4 fallback physical address carried; only used when <2 dmm units parsed; runtime fallback not observed"),
        "FB_FALLBACK_FLIP_B": (0x22B1D000, "CARRY_R4", "R4 fallback physical address carried; only used when <2 dmm units parsed; runtime fallback not observed"),
        "A7R3_PA_RENDER": (0x202E0200, "CARRY_R4", "header-only R3 legacy macro not referenced by compiled addon modules; carried from upstream R4 baseline"),
        "A7R3_PA_FLIP_A": (0x23A80000, "CARRY_R4", "header-only R3 legacy macro not referenced by compiled addon modules; carried from upstream R4 baseline"),
        "A7R3_PA_FLIP_B": (0x23B16000, "CARRY_R4", "header-only R3 legacy macro not referenced by compiled addon modules; carried from upstream R4 baseline"),
    }
    assert set(overrides) == {k for k, v in entries.items() if v["verdict"] == "FAIL_CLOSED"}
    for name, (val, verdict, ev) in overrides.items():
        rec = entries[name]
        assert rec["verdict"] == "FAIL_CLOSED" and rec["r4a"] is None
        rec["r4a"] = val
        rec["verdict"] = verdict
        rec["evidence"] = ev

    counts = {}
    for r in entries.values():
        counts[r["verdict"]] = counts.get(r["verdict"], 0) + 1
    unresolved = sorted(k for k, r in entries.items() if r["r4a"] is None or r["verdict"] in ("FAIL_CLOSED", "UNRESOLVED", "UNCLASSIFIED"))
    assert not unresolved, unresolved

    # 6. complete inline self-check rows missed by the prior 79-row pass.
    # Both stage self-check tables have 3 SYSSND rows whose slot/real literals
    # were still R4 values while the same-name #defines had been remapped.
    upstream_entries = ANALYSIS / "external_sources" / "a7r4-addon_20261223" / "addon" / "src" / "entries"
    supplement = [
        ("src/entries/a7r4_stage1.c", 43, "SYSSND_STOP", "LIBOBJ_SYSSND_STOP_SLOT", "LIBOBJ_SYSSND_STOP_REAL"),
        ("src/entries/a7r4_stage1.c", 44, "SYSSND_RESUME", "LIBOBJ_SYSSND_RESUME_SLOT", "LIBOBJ_SYSSND_RESUME_REAL"),
        ("src/entries/a7r4_stage1.c", 45, "SYSSND_SUSPEND", "LIBOBJ_SYSSND_SUSPEND_SLOT", "LIBOBJ_SYSSND_SUSPEND_REAL"),
        ("src/entries/a7r4_stage2.c", 55, "SYSSND_STOP", "LIBOBJ_SYSSND_STOP_SLOT", "LIBOBJ_SYSSND_STOP_REAL"),
        ("src/entries/a7r4_stage2.c", 56, "SYSSND_RESUME", "LIBOBJ_SYSSND_RESUME_SLOT", "LIBOBJ_SYSSND_RESUME_REAL"),
        ("src/entries/a7r4_stage2.c", 57, "SYSSND_SUSPEND", "LIBOBJ_SYSSND_SUSPEND_SLOT", "LIBOBJ_SYSSND_SUSPEND_REAL"),
    ]
    existing_inline = {(r["file"], r["line"]) for r in off["inline"]}
    for frel, line_no, label, slot_name, real_name in supplement:
        assert (frel, line_no) not in existing_inline, (frel, line_no)
        rs, rr = entries[slot_name], entries[real_name]
        assert rs["verdict"] == "STRUCT_OK" and rr["verdict"] == "STRUCT_OK"
        assert rs["r4"] is not None and rr["r4"] is not None
        src_lines = (upstream_entries / Path(frel).name).read_text(encoding="utf-8").splitlines()
        src_line = src_lines[line_no - 1]
        line_tokens = {int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]+", src_line)}
        assert rs["r4"] in line_tokens and rr["r4"] in line_tokens, (frel, line_no, src_line)
        rec = {
            "file": frel, "line": line_no, "lib": "libObj.so", "label": label,
            "old_slot": rs["r4"], "new_slot": rs["r4a"], "old_real": rr["r4"], "new_real": rr["r4a"],
            "verdict": "STRUCT_OK",
            "evidence": ("Recovered from full-port audit: upstream self-check row still held R4 literals; "
                         "slot/real values resolved through STRUCT_OK entries "
                         f"{slot_name}={rs['r4a']:#x}, {real_name}={rr['r4a']:#x}"),
        }
        off["inline"].append(rec)
    off["inline"].sort(key=lambda r: (r["file"], r["line"]))
    checks["inline_supplement"] = {
        "rows_added": len(supplement),
        "total_inline_rows": len(off["inline"]),
        "files": sorted({f for f, *_ in supplement}),
        "reason": "prior 79-row inline table omitted the 3 SYSSND self-check rows in each stage (36/39 rows)",
    }
    assert all(r.get("new") is not None for r in off["inline"] if "old" in r)
    assert all(r.get("new_slot") is not None and r.get("new_real") is not None
               for r in off["inline"] if "old_slot" in r)
    out = dict(off)
    out["scope"] = "OFFLINE_STATIC_ONLY_NO_DEVICE_IO"
    out["generated_by"] = "rev2/main/tools/derive_full_offsets.py"
    out["base_offsets_sha256"] = sha_file(BASE_OFFSETS)
    out["counts"] = counts
    out["unresolved"] = unresolved
    out["entries"] = entries
    out["full_port_evidence"] = checks
    OUT.parent.mkdir(parents=True, exist_ok=True)
    with open(OUT, "x", encoding="utf-8") as f:
        json.dump(out, f, ensure_ascii=False, indent=1)
    ev = {
        "scope": out["scope"],
        "inputs": {
            "base_offsets": {"path": str(BASE_OFFSETS), "sha256": sha_file(BASE_OFFSETS)},
            "avcam_r4": {"path": str(AVCAM_R4), "bytes": len(avcam_r4), "sha256": sha(avcam_r4)},
            "avcam_r4a": {"path": str(AVCAM_R4A), "bytes": len(avcam), "sha256": sha(avcam)},
            "libobj_r4": {"path": str(LIBOBJ_R4), "sha256": sha(l4)},
            "libobj_r4a": {"path": str(LIBOBJ_R4A), "sha256": sha(l4a)},
            "nflasha15_backup": {"path": str(nf15), "bytes": nf15.stat().st_size},
            "viewStlrec_r4": {"path": str(UXC_R4), "bytes": len(uxc_r4), "sha256": sha(uxc_r4)},
        },
        "checks": checks,
        "overrides": {k: {"r4a": f"{v[0]:#x}", "verdict": v[1], "evidence": v[2]} for k, v in overrides.items()},
        "counts": counts,
        "unresolved": unresolved,
    }
    with open(EVID, "x", encoding="utf-8") as f:
        json.dump(ev, f, ensure_ascii=False, indent=1)
    print("wrote", OUT)
    print("counts", counts, "unresolved", unresolved)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
