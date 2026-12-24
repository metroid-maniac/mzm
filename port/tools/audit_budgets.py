#!/usr/bin/env python3
"""
Audit ROM size budgets (8 MB limit + GBA byte-identity) and per-tileset
VRAM 8x8 tile / 16x16 metatile headroom for Metroid: Zero Mission NDS.

Usage:
    python3 port/tools/audit_budgets.py
    python3 port/tools/audit_budgets.py --json
    python3 port/tools/audit_budgets.py --tileset 13
"""

import argparse
import hashlib
import json
import re
import struct
import sys
from collections import defaultdict
from pathlib import Path
from typing import Dict, List, Optional, Tuple

ROOT = Path(__file__).resolve().parent.parent.parent
LIMIT_8MB = 8 * 1024 * 1024  # 8,388,608 bytes
GBA_REF_SHA256 = "76cc81452452c895bad811dbb24854a5eb201549e137d99142de7f7982039c36"

AREAS = [
    ("brinstar", "sBrinstarRoomEntries"),
    ("kraid", "sKraidRoomEntries"),
    ("norfair", "sNorfairRoomEntries"),
    ("ridley", "sRidleyRoomEntries"),
    ("tourian", "sTourianRoomEntries"),
    ("crateria", "sCrateriaRoomEntries"),
    ("chozodia", "sChozodiaRoomEntries"),
]


def parse_inc_bytes(path: Path, elem_type: str = "u8") -> bytes:
    txt = path.read_text()
    nums = [int(x.rstrip("uUlL"), 0) for x in re.findall(r"0x[0-9a-fA-F]+u?|\d+u?", txt)]
    if elem_type == "u8":
        return bytes(nums)
    if elem_type == "u16":
        return struct.pack(f"<{len(nums)}H", *nums)
    if elem_type == "u32":
        return struct.pack(f"<{len(nums)}I", *nums)
    raise ValueError(f"Unsupported elem_type: {elem_type}")


def lz77_uncomp_size(data: bytes) -> int:
    if len(data) < 4 or data[0] != 0x10:
        return len(data)
    return data[1] | (data[2] << 8) | (data[3] << 16)


class AssetLoader:
    """Resolves C symbols to either original GBA bytes or active NDS/dual bytes."""

    def __init__(self):
        self.syms: Dict[str, Tuple[str, str, Path]] = {}
        pat = re.compile(
            r"const\s+(u8|u16|u32)\s+(\w+)\[[^\]]*\]\s*=\s*\{[^}]*?#include\s+\"extracted/([^\"]+)\"",
            re.S,
        )
        seen = set()
        for d in (ROOT / "src/data/rooms", ROOT / "src/data/tilesets", ROOT / "src/data"):
            for p in d.rglob("*.c") if d.name in ("rooms", "tilesets") else d.glob("*.c"):
                if p in seen:
                    continue
                seen.add(p)
                txt = p.read_text(errors="ignore")
                for etype, sym, rel in pat.findall(txt):
                    self.syms[sym] = (etype, rel, p)

    def load_bytes(self, sym: str, nds: bool = True) -> Tuple[bytes, bool]:
        """Returns (bytes, is_overridden_in_port)."""
        etype, rel, _ = self.syms[sym]
        if nds:
            port_inc = ROOT / "port/include/extracted" / rel
            if port_inc.exists():
                return parse_inc_bytes(port_inc, etype), True
        if rel.endswith(".inc"):
            raw = ROOT / rel[:-4]
            if raw.exists():
                return raw.read_bytes(), False
        return parse_inc_bytes(ROOT / "include/extracted" / rel, etype), False


def parse_tilesets() -> Dict[int, dict]:
    txt = (ROOT / "src/data/rooms_data.c").read_text()
    m = re.search(r"const struct TilesetEntry sTilesetEntries\[\d+\]\s*=\s*\{(.*?)\n\};", txt, re.S)
    res = {}
    for idx_s, body in re.findall(r"\[(\d+)\]\s*=\s*\{([^}]+)\}", m.group(1)):
        d = {k: v.strip() for k, v in re.findall(r"\.(\w+)\s*=\s*([^,\n]+)", body)}
        res[int(idx_s)] = d
    return res


def parse_rooms() -> Dict[str, Dict[int, dict]]:
    txt = (ROOT / "src/data/rooms_data.c").read_text()
    res = {}
    for area, arr_name in AREAS:
        m = re.search(rf"const struct RoomEntryRom {arr_name}\[\d+\]\s*=\s*\{{(.*?)\n\}};", txt, re.S)
        area_rooms = {}
        for idx_s, body in re.findall(r"\[(\d+)\]\s*=\s*\{([^}]+)\}", m.group(1)):
            d = {k: v.strip() for k, v in re.findall(r"\.(\w+)\s*=\s*([^,\n]+)", body)}
            d["tileset"] = int(d["tileset"])
            area_rooms[int(idx_s)] = d
        res[area] = area_rooms
    return res


def audit_roms() -> dict:
    roms = {}
    for name in ("mzm_gba.gba", "mzm_nds.nds", "mzm_dual.gba"):
        p = ROOT / name
        if not p.exists():
            roms[name] = {"exists": False}
            continue
        data = p.read_bytes()
        total = len(data)
        pad_byte = data[-1] if total else 0
        i = total - 1
        while i > 0 and data[i] == pad_byte:
            i -= 1
        used = i + 1 if total else 0
        info = {
            "exists": True,
            "file_size": total,
            "used_bytes": used,
            "free_under_8mb_file": LIMIT_8MB - total,
            "free_under_8mb_used": LIMIT_8MB - used,
            "over_8mb": total > LIMIT_8MB,
            "tail_pad_byte": f"0x{pad_byte:02X}",
        }
        if name == "mzm_gba.gba":
            sha = hashlib.sha256(data).hexdigest()
            info["sha256"] = sha
            info["matches_baseline"] = (sha == GBA_REF_SHA256)
        roms[name] = info

    # Also inspect port/include/extracted override footprint (raw text sizes & file counts)
    ext_root = ROOT / "port/include/extracted"
    override_groups: Dict[str, dict] = defaultdict(lambda: {"files": 0, "inc_bytes": 0})
    if ext_root.exists():
        for f in ext_root.rglob("*.inc"):
            rel = f.relative_to(ext_root)
            group = "/".join(rel.parts[:3]) if len(rel.parts) >= 3 else str(rel.parent)
            override_groups[group]["files"] += 1
            override_groups[group]["inc_bytes"] += f.stat().st_size

    vrom = ROOT / "nitrofiles/mzm_vrom.bin"
    return {
        "limit_bytes": LIMIT_8MB,
        "roms": roms,
        "vrom_size": vrom.stat().st_size if vrom.exists() else None,
        "override_groups": dict(sorted(override_groups.items())),
    }


def audit_tilesets(loader: AssetLoader) -> List[dict]:
    tilesets = parse_tilesets()
    rooms = parse_rooms()

    ts_rooms: Dict[int, List[str]] = defaultdict(list)
    for area, area_rooms in rooms.items():
        for rid, r in sorted(area_rooms.items()):
            ts_rooms[r["tileset"]].append(f"{area}_{rid}")

    # In RoomLoadTileset (src/room.c):
    # - Common tiles: VRAM 0x4800..0x57FF (tiles 0x40..0xBF relative to charblock 0x4000)
    # - pTileGraphics: LZ77 -> VRAM 0x5800 upward (tile 0xC0..0x3FF, hard cap 0xC000)
    # - pBackgroundGraphics: LZ77 -> VRAM (0xFDE0 - bgGfxSize) .. 0xFDDF
    # - gTilemap DMA: sizeof(gTilemap) * 2 * sizeof(u16) = 8192 bytes = 1024 metatiles (4 u16 each)
    VRAM_TILE_START = 0x5800
    VRAM_BG12_CAP = 0xC000
    VRAM_BG3_END = 0xFDE0
    MAX_METATILES = 1024

    rows = []
    for ts_id in sorted(tilesets.keys()):
        ts = tilesets[ts_id]
        tgfx_raw, tgfx_ovr = loader.load_bytes(ts["pTileGraphics"], nds=True)
        bggfx_raw, bggfx_ovr = loader.load_bytes(ts["pBackgroundGraphics"], nds=True)
        tm_raw, tm_ovr = loader.load_bytes(ts["pTilemap"], nds=True)

        tgfx_uncomp = lz77_uncomp_size(tgfx_raw)
        bggfx_uncomp = lz77_uncomp_size(bggfx_raw)

        tile_end = VRAM_TILE_START + tgfx_uncomp
        bg_start = VRAM_BG3_END - bggfx_uncomp
        effective_cap = min(VRAM_BG12_CAP, bg_start)
        free_vram_bytes = max(0, effective_cap - tile_end)
        free_tiles_8x8 = free_vram_bytes // 32

        used_metatiles = max(0, (len(tm_raw) - 2) // 8)
        free_metatiles = max(0, MAX_METATILES - used_metatiles)

        used_rooms = ts_rooms.get(ts_id, [])
        rows.append({
            "tileset_id": ts_id,
            "tile_gfx_sym": ts["pTileGraphics"],
            "bg_gfx_sym": ts["pBackgroundGraphics"],
            "tilemap_sym": ts["pTilemap"],
            "tile_gfx_lz_bytes": len(tgfx_raw),
            "tile_gfx_uncomp_bytes": tgfx_uncomp,
            "tile_gfx_tiles": tgfx_uncomp // 32,
            "bg_gfx_uncomp_bytes": bggfx_uncomp,
            "tile_end_vram": f"0x{tile_end:04X}",
            "bg_start_vram": f"0x{bg_start:04X}",
            "free_vram_bytes": free_vram_bytes,
            "free_tiles_8x8": free_tiles_8x8,
            "next_free_tile_idx": (tile_end - 0x4000) // 32,
            "used_metatiles": used_metatiles,
            "free_metatiles": free_metatiles,
            "overridden": tgfx_ovr or bggfx_ovr or tm_ovr,
            "room_count": len(used_rooms),
            "rooms": used_rooms,
        })
    return rows


def print_report(rom_info: dict, ts_rows: List[dict], only_ts: Optional[int] = None) -> None:
    print("=" * 84)
    print("ROM SIZE BUDGET (8 MB = 8,388,608 bytes)")
    print("=" * 84)
    for name, info in rom_info["roms"].items():
        if not info.get("exists"):
            print(f"  {name:14s}  [NOT BUILT]")
            continue
        status = "OVER 8MB!" if info["over_8mb"] else "OK"
        extra = ""
        if "matches_baseline" in info:
            extra = "  SHA-256: MATCH" if info["matches_baseline"] else f"  SHA-256: MISMATCH ({info['sha256'][:12]})"
        print(
            f"  {name:14s}  file={info['file_size']:>9,d}  used={info['used_bytes']:>9,d}  "
            f"free(file)={info['free_under_8mb_file']:>7,d}  free(used)={info['free_under_8mb_used']:>7,d}  [{status}]{extra}"
        )
    if rom_info["vrom_size"] is not None:
        print(f"  {'mzm_vrom.bin':14s}  file={rom_info['vrom_size']:>9,d}")

    print("\n" + "=" * 84)
    print("TILESET VRAM & METATILE HEADROOM")
    print("=" * 84)
    print(f"{'TS':>3} {'Rooms':>5} {'8x8Used':>7} {'8x8Free':>7} {'NextIdx':>7} {'MTUsed':>6} {'MTFree':>6} {'TileEnd':>7} {'BGStart':>7}  Symbol")
    print("-" * 84)

    filtered = [r for r in ts_rows if (only_ts is None or r["tileset_id"] == only_ts)]
    tight = []
    for r in filtered:
        if r["room_count"] == 0 and only_ts is None:
            continue
        flag = " *" if r["free_tiles_8x8"] < 32 or r["free_metatiles"] < 32 else ""
        if flag:
            tight.append(r)
        print(
            f"{r['tileset_id']:>3d} {r['room_count']:>5d} {r['tile_gfx_tiles']:>7d} "
            f"{r['free_tiles_8x8']:>7d} 0x{r['next_free_tile_idx']:03X}   "
            f"{r['used_metatiles']:>6d} {r['free_metatiles']:>6d} "
            f"{r['tile_end_vram']:>7s} {r['bg_start_vram']:>7s}  {r['tile_gfx_sym']}{flag}"
        )

    if only_ts is None:
        used_ts = [r for r in ts_rows if r["room_count"] > 0]
        print("-" * 84)
        print(
            f"Active tilesets: {len(used_ts)} / {len(ts_rows)} | "
            f"Tight (<32 free 8x8 tiles or <32 free metatiles): {len(tight)} (marked with *)"
        )
        if tight:
            print("Tight tilesets:", ", ".join(f"TS{r['tileset_id']} ({r['free_tiles_8x8']}t/{r['free_metatiles']}mt)" for r in tight))


def main():
    ap = argparse.ArgumentParser(description="Audit MZM NDS ROM and tileset budgets.")
    ap.add_argument("--json", action="store_true", help="Emit JSON report to stdout")
    ap.add_argument("--tileset", type=int, default=None, help="Inspect a single tileset ID")
    args = ap.parse_args()

    loader = AssetLoader()
    rom_info = audit_roms()
    ts_rows = audit_tilesets(loader)

    if args.json:
        out = {"rom_budget": rom_info, "tilesets": ts_rows}
        print(json.dumps(out, indent=2))
    else:
        print_report(rom_info, ts_rows, only_ts=args.tileset)


if __name__ == "__main__":
    main()
