#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Generate the full A7R4A 1.11 port source tree (no fail-closed guards or empty stubs).

Reads:
  - upstream addon/src/** (read-only)
  - rev2/main/evidence/offsets_addon_r4a_full.json
  - rev2/main/kmod/a7r4_fl4_ko_blob.h (built R4A-adapted FL4.KO blob)
  - upstream addon/kmod/a7r4_fl4_{abi,data}.h (included by a7r4_lut.c)
Writes:
  - rev2/main/port/src/**
  - rev2/main/port/kmod/{a7r4_fl4_abi.h,a7r4_fl4_data.h}
  - rev2/main/port/manifest.json
"""
from __future__ import annotations

import hashlib
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
MAIN = HERE.parent
WS = MAIN.parent.parent
ANALYSIS = WS.parent
ADDON_SRC = ANALYSIS / "external_sources" / "a7r4-addon_20261223" / "addon" / "src"
ADDON_KMOD = ANALYSIS / "external_sources" / "a7r4-addon_20261223" / "addon" / "kmod"
OFFSETS = MAIN / "evidence" / "offsets_addon_r4a_full.json"
KO_BLOB = MAIN / "kmod" / "a7r4_fl4_ko_blob.h"
OUT = MAIN / "port"

DEF_RE = re.compile(r"^(\s*#define\s+)([A-Za-z_]\w*)(\s+)(0x[0-9a-fA-F]+)([uUlL]*)(.*)$")
HEX_RE = re.compile(r"0x[0-9a-fA-F]+")

# All model-specific literals in definitions (including duplicate macro names in
# diagnostic-only files) are resolved through the shared define table. No bypasses.
EXTRA_RULES = []


def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def write_new(path: Path, data: bytes):
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "xb") as f:
        f.write(data)


def fmt_like(newv: int, token: str, suffix: str) -> str:
    w = max(len(token) - 2, 1)
    upper = not token[2:].islower()
    f = ("0x%0" + str(w) + ("X" if upper else "x")) % newv
    if len(f) - 2 < w:
        f = "0x" + f[2:].zfill(w)
    return f + suffix


def main() -> int:
    if OUT.exists():
        raise SystemExit(f"refusing: output exists: {OUT}")
    off = json.loads(OFFSETS.read_text(encoding="utf-8"))
    entries = off["entries"]
    inline_by_line = {}
    for r in off["inline"]:
        inline_by_line.setdefault((r["file"], r["line"]), []).append(r)

    rewrites = []
    unchanged = 0
    fails = []
    file_records = []

    for p in sorted(ADDON_SRC.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(ADDON_SRC).as_posix()
        if rel == "modules/a7r4_fl4_ko_blob.h":
            continue  # written from the freshly built R4A-adapted KO below
        raw = p.read_bytes()
        text = raw.decode("utf-8", errors="surrogateescape").replace("\r\n", "\n").replace("\r", "\n")
        lines = text.splitlines(keepends=True)
        out_lines = []
        for i, line in enumerate(lines, 1):
            newline = line
            m = DEF_RE.match(line)
            if m:
                prefix, name, ws, tok, suf, rest = m.groups()
                v = int(tok, 16)
                rec = entries.get(name)
                if rec is not None:
                    verdict = rec["verdict"]
                    if verdict in ("FIX", "STRUCT_OK", "CROSS_VERIFIED", "CARRY_R4"):
                        nv = rec["r4a"]
                        if nv is None:
                            fails.append({"file": rel, "line": i, "name": name, "why": "null r4a"})
                        elif nv == v:
                            unchanged += 1
                        else:
                            ntok = fmt_like(nv, tok, suf)
                            newline = prefix + name + ws + ntok + rest + ("\n" if line.endswith("\n") else "")
                            rewrites.append({"file": rel, "line": i, "name": name, "old": v,
                                             "new": nv, "verdict": verdict, "kind": "define"})
                    else:
                        unchanged += 1
            else:
                key = ("src/" + rel, i)
                rows = inline_by_line.get(key)
                if rows:
                    vmap = {}
                    for r in rows:
                        if "old_slot" in r:
                            if r.get("new_slot") is not None:
                                vmap[r["old_slot"]] = r["new_slot"]
                            if r.get("new_real") is not None:
                                vmap[r["old_real"]] = r["new_real"]
                        else:
                            if r.get("new") is not None:
                                vmap[r["old"]] = r["new"]
                            if r.get("new_size") is not None:
                                vmap[r["old_size"]] = r["new_size"]

                    def repl(mm):
                        t = mm.group(0)
                        vv = int(t, 16)
                        if vv in vmap:
                            nv = vmap[vv]
                            rewrites.append({"file": rel, "line": i, "old": vv, "new": nv,
                                             "verdict": "inline", "kind": "inline"})
                            upper = any(c.isupper() for c in t[2:])
                            return ("0x%08X" % nv) if upper else ("0x%08x" % nv)
                        return t
                    newline = HEX_RE.sub(repl, line)
            out_lines.append(newline)
        text2 = "".join(out_lines)
        for rule_rel, old, new, why in EXTRA_RULES:
            if rule_rel != rel:
                continue
            if text2.count(old) != 1:
                fails.append({"file": rel, "why": f"extra rule anchor count != 1: {old!r}"})
            else:
                text2 = text2.replace(old, new, 1)
                rewrites.append({"file": rel, "line": 0, "kind": "extra_literal",
                                 "old": old, "new": new, "verdict": "FIX", "evidence": why})
        data = text2.encode("utf-8", errors="surrogateescape")
        write_new(OUT / "src" / rel, data)
        file_records.append({"path": f"src/{rel}", "bytes": len(data), "sha256": sha(data)})

    # R4A-built kernel module blob, not upstream R4 1.20 blob
    blob_data = KO_BLOB.read_bytes()
    write_new(OUT / "src" / "modules" / "a7r4_fl4_ko_blob.h", blob_data)
    file_records.append({"path": "src/modules/a7r4_fl4_ko_blob.h", "bytes": len(blob_data),
                         "sha256": sha(blob_data), "note": "generated from R4A-adapted a7r4_fl4.ko"})

    # shared ABI/data headers used by a7r4_lut.c via ../../kmod/
    for fn in ("a7r4_fl4_abi.h", "a7r4_fl4_data.h"):
        data = (ADDON_KMOD / fn).read_bytes()
        write_new(OUT / "kmod" / fn, data)
        file_records.append({"path": f"kmod/{fn}", "bytes": len(data), "sha256": sha(data),
                             "note": "unmodified upstream header (no R4 absolute addresses)"})

    manifest = {
        "scope": "OFFLINE_STATIC_ONLY_NO_DEVICE_IO",
        "target": "ILCE-7RM4A FW 1.11",
        "generated_by": str(Path(__file__).resolve()),
        "offsets_json_sha256": sha(OFFSETS.read_bytes()),
        "ko_blob_sha256": sha(blob_data),
        "rewrites": rewrites,
        "rewrite_counts": {
            "total": len(rewrites),
            "defines": sum(1 for r in rewrites if r["kind"] == "define"),
            "inline": sum(1 for r in rewrites if r["kind"] == "inline"),
            "extra_literals": sum(1 for r in rewrites if r["kind"] == "extra_literal"),
            "guards": 0,
        },
        "defines_unchanged": unchanged,
        "failures": fails,
        "files": file_records,
    }
    write_new(OUT / "manifest.json", json.dumps(manifest, ensure_ascii=False, indent=1).encode("utf-8"))
    print("wrote", OUT, "files", len(file_records), "rewrites", manifest["rewrite_counts"],
          "unchanged", unchanged, "failures", len(fails))
    if fails:
        print("FAILURES:", fails[:10])
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
