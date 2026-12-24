#!/usr/bin/env python3
"""
Apply declarative per-room BG1/BG2 tilemap patches from port/tools/room_patches/*.json
to port/include/extracted/data/rooms/<area>/*_bg{1,2}.gfx.inc.

Strictly reads untouched original GBA room data as the base, applies patches,
RLE-compresses, writes NDS/dual overrides to port/include/extracted/, and ensures
C/H declarations are unsized under `#if defined(NDS) || defined(DUAL_MODE)` while
keeping pure GBA builds byte-identical.

Patch JSON schema (port/tools/room_patches/<area>.json):
{
  "norfair_30": {
    "bg1": [
      {"x": 4, "y": 1, "mt": "0x0080"},
      {"x0": 5, "x1": 150, "y": 1, "mt": "0x0081"}
    ],
    "bg2": [ ... ]
  }
}
"""

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Dict, List, Tuple

sys.path.insert(0, str(Path(__file__).resolve().parent))
import audit_budgets as ab
import review_gallery as rg

ROOT = ab.ROOT
PATCH_DIR = Path(__file__).resolve().parent / "room_patches"


def _rle_encode_pass(data: List[int], num_bytes: int) -> bytes:
    max_run = 0x7F if num_bytes == 1 else 0x7FFF
    rle_flag = 0x80 if num_bytes == 1 else 0x8000
    min_run = 3 if num_bytes == 1 else 4
    out = bytearray([num_bytes])
    n = len(data)
    i = 0
    while i < n:
        run_val = data[i]
        run_len = 1
        while i + run_len < n and data[i + run_len] == run_val and run_len < max_run:
            run_len += 1
        if run_len >= min_run:
            hdr = rle_flag | run_len
            if num_bytes == 1:
                out.append(hdr)
            else:
                out.extend([(hdr >> 8) & 0xFF, hdr & 0xFF])
            out.append(run_val)
            i += run_len
        else:
            lit_start = i
            lit_len = 0
            while i < n and lit_len < max_run:
                v = data[i]
                rl = 1
                while i + rl < n and data[i + rl] == v and rl < min_run:
                    rl += 1
                if rl >= min_run:
                    break
                i += 1
                lit_len += 1
            if num_bytes == 1:
                out.append(lit_len)
            else:
                out.extend([(lit_len >> 8) & 0xFF, lit_len & 0xFF])
            out.extend(data[lit_start : lit_start + lit_len])
    out.extend([0] * num_bytes)
    return bytes(out)


def rle_compress(w: int, h: int, tiles: List[int]) -> bytes:
    out = bytearray([w, h])
    for shift in (0, 8):
        plane = [(t >> shift) & 0xFF for t in tiles]
        p1 = _rle_encode_pass(plane, 1)
        p2 = _rle_encode_pass(plane, 2)
        out.extend(p1 if len(p1) <= len(p2) else p2)
    return bytes(out)


def write_u8_inc(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    lines = []
    for i in range(0, len(data), 16):
        chunk = data[i : i + 16]
        lines.append("    " + ", ".join(f"0x{b:02x}" for b in chunk) + ",")
    path.write_text("\n".join(lines) + "\n")


def ensure_unsized_decl(sym: str, c_path: Path, area: str) -> None:
    """Ensure C definition and area header declare `sym` unsized (or guarded unsized)."""
    # C file
    ctxt = c_path.read_text()
    c_pat = re.compile(rf"(const\s+u8\s+{re.escape(sym)})\[(\d+)\]")
    if c_pat.search(ctxt):
        ctxt = c_pat.sub(r"\1[]", ctxt)
        c_path.write_text(ctxt)

    # Area header file
    h_path = ROOT / f"include/data/rooms/{area}_rooms_data.h"
    if h_path.exists():
        htxt = h_path.read_text()
        h_pat = re.compile(rf"(extern\s+const\s+u8\s+{re.escape(sym)})\[(\d+)\]")
        if h_pat.search(htxt):
            htxt = h_pat.sub(r"\1[]", htxt)
            h_path.write_text(htxt)


def parse_mt(val) -> int:
    if isinstance(val, int):
        return val
    return int(str(val), 0)


def apply_ops(w: int, h: int, grid: List[int], ops: List[dict]) -> int:
    changed = 0
    for op in ops:
        mt = parse_mt(op["mt"])
        if "x" in op and "y" in op:
            xs = [int(op["x"])]
            ys = [int(op["y"])]
        else:
            x0 = int(op.get("x0", op.get("x", 0)))
            x1 = int(op.get("x1", x0))
            y0 = int(op.get("y0", op.get("y", 0)))
            y1 = int(op.get("y1", y0))
            xs = list(range(min(x0, x1), max(x0, x1) + 1))
            ys = list(range(min(y0, y1), max(y0, y1) + 1))
        for y in ys:
            if not (0 <= y < h):
                raise ValueError(f"y={y} out of bounds [0, {h})")
            for x in xs:
                if not (0 <= x < w):
                    raise ValueError(f"x={x} out of bounds [0, {w})")
                idx = y * w + x
                if grid[idx] != mt:
                    grid[idx] = mt
                    changed += 1
    return changed


def apply_patches(area_filter: str = None) -> List[str]:
    loader = ab.AssetLoader()
    all_rooms = ab.parse_rooms()
    modified_rooms = []

    if not PATCH_DIR.exists():
        print(f"No patch directory at {PATCH_DIR}")
        return modified_rooms

    files = sorted(PATCH_DIR.glob("*.json"))
    for pf in files:
        if area_filter and pf.stem != area_filter:
            continue
        data = json.loads(pf.read_text())
        for room_key, layers in sorted(data.items()):
            m = re.match(r"^([a-z]+)_(\d+)$", room_key)
            if not m:
                raise ValueError(f"Invalid room key: {room_key}")
            area, rid = m.group(1), int(m.group(2))
            room = all_rooms[area][rid]
            for layer_name, field in (("bg0", "pBg0Data"), ("bg1", "pBg1Data"), ("bg2", "pBg2Data")):
                ops = layers.get(layer_name)
                if not ops:
                    continue
                sym = room[field]
                etype, rel, c_path = loader.syms[sym]
                raw, _ = loader.load_bytes(sym, nds=False)
                w, h, grid = rg.rle_decompress(raw)
                n_changed = apply_ops(w, h, grid, ops)
                comp = rle_compress(w, h, grid)
                # Verify round-trip
                w2, h2, g2 = rg.rle_decompress(comp)
                assert (w2, h2, g2) == (w, h, grid), f"RLE roundtrip mismatch for {room_key} {layer_name}"
                out_path = ROOT / "port/include/extracted" / rel
                write_u8_inc(out_path, comp)
                ensure_unsized_decl(sym, c_path, area)
                # Invalidate stale build .o/.d if they still point at include/extracted/
                rel_c = c_path.relative_to(ROOT / "src")
                for bdir in ("build", "build_dual"):
                    dep = ROOT / bdir / "mzm" / rel_c.with_suffix(".d")
                    obj = ROOT / bdir / "mzm" / rel_c.with_suffix(".o")
                    if dep.exists() and f"port/include/extracted/{rel}" not in dep.read_text():
                        dep.unlink(missing_ok=True)
                        obj.unlink(missing_ok=True)
                print(f"  {room_key:14s} {layer_name.upper()}: {n_changed:3d} tiles changed ({len(raw)} -> {len(comp)} bytes) -> {out_path.relative_to(ROOT)}")
                if room_key not in modified_rooms:
                    modified_rooms.append(room_key)
    return modified_rooms


def main():
    ap = argparse.ArgumentParser(description="Apply declarative room patches from port/tools/room_patches/*.json.")
    ap.add_argument("--area", type=str, default=None, help="Only apply patches for this area")
    args = ap.parse_args()
    mods = apply_patches(area_filter=args.area)
    print(f"Applied patches to {len(mods)} room(s).")


if __name__ == "__main__":
    main()
