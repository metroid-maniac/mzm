#!/usr/bin/env python3
"""
Extend gameplay room BG1 and BG2 tilemaps into newly uncovered 256x192 NDS
viewport border tiles (outer borders and interior scroll lock borders) using
only existing tiles from each room's tileset.

Strictly preserves every tile inside the original 240x160 GBA viewport.
Reads untouched source binaries from data/rooms/ so this script is idempotent.
Writes NDS-only overrides to port/include/extracted/data/rooms/ (keeping pure
GBA builds byte-identical) and makes modified C array declarations unsized.
"""

import argparse
import os
import re
import struct
from collections import Counter, defaultdict
from pathlib import Path
from typing import Dict, List, Optional, Set, Tuple
import numpy as np

ROOT = Path(__file__).resolve().parent.parent.parent

AREAS = [
    ("brinstar", "sBrinstarRoomEntries"),
    ("kraid", "sKraidRoomEntries"),
    ("norfair", "sNorfairRoomEntries"),
    ("ridley", "sRidleyRoomEntries"),
    ("tourian", "sTourianRoomEntries"),
    ("crateria", "sCrateriaRoomEntries"),
    ("chozodia", "sChozodiaRoomEntries"),
]

# Common flat/blank/void metatiles that indicate unpainted or recessed border padding
FLAT_COMMON = {0x0000, 0x0050, 0x0051, 0x005F}


def decompress_lz77(data: bytes) -> bytes:
    assert data and data[0] == 0x10
    size = data[1] | (data[2] << 8) | (data[3] << 16)
    out = bytearray()
    pos = 4
    while len(out) < size and pos < len(data):
        flags = data[pos]
        pos += 1
        for bit in range(7, -1, -1):
            if len(out) >= size:
                break
            if flags & (1 << bit):
                b1, b2 = data[pos], data[pos + 1]
                pos += 2
                length = ((b1 >> 4) & 0xF) + 3
                disp = (((b1 & 0xF) << 8) | b2) + 1
                for _ in range(length):
                    out.append(out[-disp])
            else:
                out.append(data[pos])
                pos += 1
    assert len(out) == size
    return bytes(out)


def rle_decompress(raw: bytes) -> Tuple[int, int, List[int]]:
    w, h = raw[0], raw[1]
    out = [0] * (w * h)
    pos = 2
    for shift in (0, 8):
        num_bytes = raw[pos]
        pos += 1
        idx = 0
        while True:
            if num_bytes == 1:
                val = raw[pos]
                pos += 1
                if val == 0:
                    break
                if val & 0x80:
                    cnt = val & 0x7F
                    b = raw[pos]
                    pos += 1
                    if b:
                        for _ in range(cnt):
                            out[idx] |= b << shift
                            idx += 1
                    else:
                        idx += cnt
                else:
                    for _ in range(val):
                        b = raw[pos]
                        pos += 1
                        out[idx] |= b << shift
                        idx += 1
            else:
                val = (raw[pos] << 8) | raw[pos + 1]
                pos += 2
                if val == 0:
                    break
                if val & 0x8000:
                    cnt = val & 0x7FFF
                    b = raw[pos]
                    pos += 1
                    if b:
                        for _ in range(cnt):
                            out[idx] |= b << shift
                            idx += 1
                    else:
                        idx += cnt
                else:
                    for _ in range(val):
                        b = raw[pos]
                        pos += 1
                        out[idx] |= b << shift
                        idx += 1
    return w, h, out


def _rle_encode_pass(data: List[int], num_bytes: int) -> bytes:
    max_run = 0x7F if num_bytes == 1 else 0x7FFF
    rle_flag = 0x80 if num_bytes == 1 else 0x8000
    min_run = 3 if num_bytes == 1 else 4
    out = bytearray([num_bytes])
    n = len(data)
    i = 0

    def emit_count(val: int) -> None:
        if num_bytes == 1:
            out.append(val)
        else:
            out.append((val >> 8) & 0xFF)
            out.append(val & 0xFF)

    while i < n:
        run_len = 1
        while i + run_len < n and run_len < max_run and data[i + run_len] == data[i]:
            run_len += 1
        if run_len >= min_run:
            emit_count(rle_flag | run_len)
            out.append(data[i])
            i += run_len
        else:
            lit_start = i
            while i < n and (i - lit_start) < max_run:
                rl = 1
                while i + rl < n and rl < min_run and data[i + rl] == data[i]:
                    rl += 1
                if rl >= min_run and i > lit_start:
                    break
                i += 1
            lit_len = i - lit_start
            emit_count(lit_len)
            out.extend(data[lit_start:i])

    emit_count(0)
    return bytes(out)


def rle_compress(w: int, h: int, tiles: List[int]) -> bytes:
    out = bytearray([w, h])
    for shift in (0, 8):
        plane = [(t >> shift) & 0xFF for t in tiles]
        p1 = _rle_encode_pass(plane, 1)
        p2 = _rle_encode_pass(plane, 2)
        out.extend(p1 if len(p1) <= len(p2) else p2)
    return bytes(out)


def parse_inc_bytes(path: Path, elem_type: str = "u8") -> bytes:
    txt = path.read_text()
    nums = [int(x.rstrip("uUlL"), 0) for x in re.findall(r"0x[0-9a-fA-F]+u?|\d+u?", txt)]
    if elem_type == "u8":
        return bytes(nums)
    if elem_type == "u16":
        return struct.pack(f"<{len(nums)}H", *nums)
    if elem_type == "u32":
        return struct.pack(f"<{len(nums)}I", *nums)
    raise ValueError(elem_type)


class SymbolIndex:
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

    def load_orig_bytes(self, sym: str) -> bytes:
        etype, rel, _ = self.syms[sym]
        if rel.endswith(".inc"):
            raw = ROOT / rel[:-4]
            if raw.exists():
                return raw.read_bytes()
        return parse_inc_bytes(ROOT / "include/extracted" / rel, etype)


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


def parse_scrolls() -> Dict[str, Dict[int, List[dict]]]:
    res: Dict[str, Dict[int, List[dict]]] = {a: {} for a, _ in AREAS}
    pat = re.compile(r"const u8 s(\w+)_(\d+)_Scrolls\[[^\]]*\]\s*=\s*\{([^}]+)\};", re.S)
    for area, _ in AREAS:
        for p in sorted((ROOT / "src/data/rooms" / area).glob("*.c")):
            txt = p.read_text(errors="ignore")
            for m in pat.finditer(txt):
                body = re.sub(r"//[^\n]*", "", m.group(3))
                body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
                vals = []
                for t in [x.strip() for x in body.split(",") if x.strip()]:
                    if t == "UCHAR_MAX":
                        vals.append(255)
                    elif t.startswith("0x"):
                        vals.append(int(t, 16))
                    elif t.isdigit():
                        vals.append(int(t))
                    else:
                        vals.append(t)
                room_id, n_scrolls = vals[0], vals[1]
                scrolls = []
                pos = 2
                for _ in range(n_scrolls):
                    scrolls.append({
                        "xStart": vals[pos], "xEnd": vals[pos + 1],
                        "yStart": vals[pos + 2], "yEnd": vals[pos + 3],
                        "breakableDir": vals[pos + 6], "breakableExt": vals[pos + 7],
                    })
                    pos += 8
                res[area][room_id] = scrolls
    return res


def parse_clipdata_collision_types() -> List[int]:
    txt = (ROOT / "src/data/clipdata_types.c").read_text()
    m = re.search(r"const u8 sClipdataCollisionTypes\[CLIPDATA_COUNT\]\s*=\s*\{(.*?)\n\};", txt, re.S)
    hdr = (ROOT / "include/constants/clipdata.h").read_text()
    consts = {}
    for dm in re.finditer(r"#define\s+(CLIPDATA_\w+)\s+(0x[0-9a-fA-F]+|\d+)", hdr):
        consts[dm.group(1)] = int(dm.group(2), 0)
    for em_blk in re.finditer(r"(?:enum\s+\w*|MAKE_ENUM\([^)]+\))\s*\{([^}]+)\}", hdr, re.S):
        val = 0
        for line in em_blk.group(1).splitlines():
            line = re.sub(r"//.*", "", line).strip()
            if not line:
                continue
            em = re.match(r"(\w+)(?:\s*=\s*([^,]+))?", line)
            if em:
                name, expr = em.group(1), em.group(2)
                if expr:
                    try:
                        val = int(eval(expr.strip(), {"__builtins__": {}}, consts))
                    except Exception:
                        continue
                consts[name] = val
                val += 1
    out = [0] * 256
    for idx_s, cname in re.findall(r"\[(\w+)\]\s*=\s*(CLIPDATA_TYPE_\w+)", m.group(1)):
        idx = consts[idx_s] if idx_s in consts else int(idx_s, 0)
        if 0 <= idx < 256 and cname in consts:
            out[idx] = consts[cname]
    return out


def bgr555_to_rgb(pal_bytes: bytes) -> np.ndarray:
    vals = struct.unpack(f"<{len(pal_bytes) // 2}H", pal_bytes)
    rgb = np.zeros((len(vals), 3), dtype=np.uint8)
    for i, c in enumerate(vals):
        r, g, b = (c & 0x1F) << 3, ((c >> 5) & 0x1F) << 3, ((c >> 10) & 0x1F) << 3
        rgb[i] = (r | (r >> 5), g | (g >> 5), b | (b >> 5))
    return rgb


def decode_4bpp_tiles(raw: bytes) -> np.ndarray:
    n = len(raw) // 32
    arr = np.frombuffer(raw[: n * 32], dtype=np.uint8).reshape(n, 8, 4)
    out = np.empty((n, 8, 8), dtype=np.uint8)
    out[:, :, 0::2] = arr & 0xF
    out[:, :, 1::2] = (arr >> 4) & 0xF
    return out


class TilesetRenderer:
    def __init__(self, syms: SymbolIndex, ts_entry: dict):
        self.pal = np.zeros((256, 3), dtype=np.uint8)
        cpal = syms.load_orig_bytes("sCommonTilesPal")
        dpal = syms.load_orig_bytes("sDoorTransitionPal")
        c_rgb = bgr555_to_rgb(cpal + dpal[: 2 * 16 * 2])
        self.pal[: len(c_rgb)] = c_rgb
        ts_rgb = bgr555_to_rgb(syms.load_orig_bytes(ts_entry["pPalette"]))
        n_copy = min(len(ts_rgb) - 16, 13 * 16)
        if n_copy > 0:
            self.pal[3 * 16 : 3 * 16 + n_copy] = ts_rgb[16 : 16 + n_copy]

        vram = bytearray(0x10000)
        cgfx = syms.load_orig_bytes("sCommonTilesGfx")
        vram[0x4800 : 0x4800 + len(cgfx)] = cgfx
        tgfx = decompress_lz77(syms.load_orig_bytes(ts_entry["pTileGraphics"]))
        end_t = min(0x10000, 0x5800 + len(tgfx))
        vram[0x5800:end_t] = tgfx[: end_t - 0x5800]
        self.tiles = decode_4bpp_tiles(bytes(vram[0x4000:0xC000]))

        tm_raw = syms.load_orig_bytes(ts_entry["pTilemap"])
        self.metatiles = struct.unpack(f"<{(len(tm_raw) - 2) // 2}H", tm_raw[2:])
        self.num_metatiles = len(self.metatiles) // 4
        self._cache: Dict[int, Tuple[np.ndarray, np.ndarray, bool]] = {}

    def get_mt(self, mt: int) -> Tuple[np.ndarray, np.ndarray, bool]:
        if mt not in self._cache:
            rgb = np.zeros((16, 16, 3), dtype=np.uint8)
            mask = np.zeros((16, 16), dtype=bool)
            off = mt * 4
            if 0 <= off and off + 4 <= len(self.metatiles):
                for i, (dy, dx) in enumerate(((0, 0), (0, 8), (8, 0), (8, 8))):
                    e = self.metatiles[off + i]
                    tidx = e & 0x3FF
                    px = self.tiles[tidx] if tidx < len(self.tiles) else np.zeros((8, 8), dtype=np.uint8)
                    if (e >> 10) & 1:
                        px = px[:, ::-1]
                    if (e >> 11) & 1:
                        px = px[::-1, :]
                    bank = (e >> 12) & 0xF
                    rgb[dy : dy + 8, dx : dx + 8] = self.pal[bank * 16 + px]
                    mask[dy : dy + 8, dx : dx + 8] = px != 0
            is_flat = (not mask.any()) or (mask.all() and bool(np.all(rgb == rgb[0, 0])))
            self._cache[mt] = (rgb, mask, is_flat)
        return self._cache[mt]


def edge_slice(rgb: np.ndarray, mask: np.ndarray, side: str, depth: int = 0):
    if side == "top":
        return rgb[depth, :], mask[depth, :]
    if side == "bot":
        return rgb[15 - depth, :], mask[15 - depth, :]
    if side == "left":
        return rgb[:, depth], mask[:, depth]
    if side == "right":
        return rgb[:, 15 - depth], mask[:, 15 - depth]
    raise ValueError(side)


def seam_error(ts_r: TilesetRenderer, in_mt: int, out_mt: int, i_edge: str, o_edge: str) -> float:
    ir, im, _ = ts_r.get_mt(in_mt)
    cr, cm, _ = ts_r.get_mt(out_mt)
    tot = 0.0
    for depth, wgt in ((0, 0.65), (1, 0.35)):
        a, am = edge_slice(ir, im, i_edge, depth)
        b, bm = edge_slice(cr, cm, o_edge, depth)
        a2 = np.where(am[:, None], a, 0).astype(float)
        b2 = np.where(bm[:, None], b, 0).astype(float)
        op_pen = np.where(am != bm, 80.0, 0.0)
        tot += wgt * float(np.mean(np.abs(a2 - b2)) + np.mean(op_pen))
    return tot


def seam_is_abrupt(ts_r: TilesetRenderer, in_mt: int, out_mt: int, i_edge: str, o_edge: str) -> bool:
    ir0, im0, _ = ts_r.get_mt(in_mt)
    or0, om0, _ = ts_r.get_mt(out_mt)
    o_rgb, o_m = edge_slice(or0, om0, o_edge, 0)
    for depth in (0, 1):
        i_rgb, i_m = edge_slice(ir0, im0, i_edge, depth)
        op_diff = (i_m != o_m) & ((i_m & (np.max(i_rgb, axis=1) >= 24)) | (o_m & (np.max(o_rgb, axis=1) >= 24)))
        col_diff = (i_m & o_m) & (np.max(np.abs(i_rgb.astype(int) - o_rgb.astype(int)), axis=1) >= 24)
        if int(np.sum(op_diff | col_diff)) >= 4:
            return True
    return False


def compute_visibility_masks(w: int, h: int, room_scrolls: List[dict]) -> Tuple[np.ndarray, np.ndarray]:
    gba = np.zeros((h, w), dtype=bool)
    nds = np.zeros((h, w), dtype=bool)
    rects = []
    if not room_scrolls:
        rects.append((2, w - 3, 2, h - 3))
    else:
        for s in room_scrolls:
            x0, x1, y0, y1 = s["xStart"], s["xEnd"], s["yStart"], s["yEnd"]
            if not all(isinstance(v, int) for v in (x0, x1, y0, y1)):
                rects.append((2, w - 3, 2, h - 3))
                continue
            rects.append((x0, x1, y0, y1))
            bdir, bext = s["breakableDir"], s["breakableExt"]
            if isinstance(bdir, int) and isinstance(bext, int) and bdir in (0, 1, 2, 3) and bext != 255:
                ex0, ex1, ey0, ey1 = x0, x1, y0, y1
                if bdir == 0: ex0 = bext
                elif bdir == 1: ex1 = bext
                elif bdir == 2: ey0 = bext
                elif bdir == 3: ey1 = bext
                rects.append((ex0, ex1, ey0, ey1))
    for x0, x1, y0, y1 in rects:
        gba[max(0, y0) : min(h, y1 + 1), max(0, x0) : min(w, x1 + 1)] = True
        nds[max(0, y0 - 1) : min(h, y1 + 2), max(0, x0 - 1) : min(w, x1 + 2)] = True
    return gba, nds


# =============================================================================
# Tier 1: Hand-verified per-tileset rules (preserving all Norfair rules + iconic rooms)
# =============================================================================
HAND_TOP_RULES: Dict[int, Dict[int, object]] = {
    # Existing verified Norfair rules
    13: {
        0xBA: 0x85, 0xBB: 0x85, 0xBC: 0x86, 0xBD: 0x87, 0xBE: 0x85,
        0xED: 0xDD, 0xEE: 0xDE, 0x8B: 0x7B, 0xF0: 0x100,
    },
    14: {
        0x6C: [0x77, 0x78, 0x79, 0x7A], 0x6D: [0x77, 0x78, 0x79, 0x7A],
        0x6E: [0x77, 0x78, 0x79, 0x7A], 0x6F: [0x77, 0x78, 0x79, 0x7A],
        0x10C: 0xFC, 0x10D: 0xFD, 0x10E: 0xFE, 0x10F: 0xFF, 0xF0: 0x100,
        0x60: 0x80, 0x70: 0x80, 0x80: 0x80, 0x90: 0x80, 0xA0: 0x80,
        0x64: 0x84, 0x74: 0x84, 0x84: 0x84, 0x94: 0x84, 0xA4: 0x84,
        0x65: 0x85, 0x75: 0x85, 0x85: 0x85, 0x95: 0x85, 0xA5: 0x85,
        0x66: 0x86, 0x76: 0x86, 0x86: 0x86, 0x96: 0x86, 0xA6: 0x86,
    },
    16: {
        0xBA: 0xA5, 0xBB: 0xA6, 0xBC: 0xA7, 0xBD: 0xA8, 0xBE: 0xA9,
        0xA2: 0x92, 0xA0: 0x80, 0xA4: 0x84, 0x1AA: 0xA6,
    },
    19: {
        0xBA: 0xA1, 0xBB: 0xA2, 0xBC: 0xA3, 0xBD: 0xA2, 0xBE: 0xA1,
        0x106: 0xF6,
        0x80: 0x80, 0x90: 0x80, 0xA0: 0x80, 0x84: 0x84, 0x94: 0x84, 0xA4: 0x84,
    },
    # Tourian Mother Brain rooms (ts=26, 69): continue ceiling girder beam above pipes
    26: {
        0x7A: [0xE7, 0xE8], 0x78: 0xE7, 0x79: 0xE8, 0x6F: 0xE7,
        0x70: 0xE8, 0x71: 0xE7, 0x7B: 0xE7, 0x7C: 0xE8,
        0x6E: 0xE8, 0x77: 0xE7, 0xCE: 0xE7, 0xAC: 0xE8, 0xCB: 0xE7,
    },
    69: {
        0x7A: [0xE7, 0xE8], 0x78: 0xE7, 0x79: 0xE8, 0x6F: 0xE7,
        0x70: 0xE8, 0x71: 0xE7, 0x7B: 0xE7, 0x7C: 0xE8,
        0x6E: 0xE8, 0x77: 0xE7, 0xCE: 0xE7, 0xAC: 0xE8, 0xCB: 0xE7,
    },
}

HAND_BOT_RULES: Dict[int, Dict[int, object]] = {
    12: {0x61: 0x61, 0xF1: 0xF1, 0xD0: 0xD0, 0x8B: 0x8B},
    13: {
        0xCA: 0x12F, 0xCB: 0x75, 0xCC: 0x76, 0xCD: 0x77, 0xCE: 0x12F,
        0xF0: 0x100, 0x70: 0x80, 0x80: 0x80, 0x74: 0x84, 0x84: 0x84,
        0x1AF: 0x1DF, 0x18E: 0x1DE,
    },
    14: {
        0x7C: [0x67, 0x68, 0x69, 0x6A], 0x7D: [0x67, 0x68, 0x69, 0x6A],
        0x7E: [0x67, 0x68, 0x69, 0x6A], 0x7F: [0x67, 0x68, 0x69, 0x6A],
        0xB0: 0xC0, 0xB1: 0xC1, 0xB2: 0xC2, 0xB3: 0xC3, 0xF0: 0x100,
        0x60: 0x80, 0x70: 0x80, 0x80: 0x80, 0x90: 0x80, 0xA0: 0x80,
        0x64: 0x84, 0x74: 0x84, 0x84: 0x84, 0x94: 0x84, 0xA4: 0x84,
        0x65: 0x85, 0x75: 0x85, 0x85: 0x85, 0x95: 0x85, 0xA5: 0x85,
        0x66: 0x86, 0x76: 0x86, 0x86: 0x86, 0x96: 0x86, 0xA6: 0x86,
    },
    16: {
        0xCA: 0x75, 0xCB: 0x76, 0xCC: 0x77, 0xCD: 0x78, 0xCE: 0x79,
        0x80: 0x71, 0x16C: 0x17C, 0x18F: 0x73,
        0x71: 0x81, 0x73: 0x83, 0x75: 0x85, 0x76: 0x86, 0x77: 0x87, 0x78: 0x88, 0x79: 0x89,
    },
    19: {
        0xCA: 0x61, 0xCB: 0x62, 0xCC: 0x63, 0xCD: 0x62, 0xCE: 0x61,
        0x70: 0x80, 0x80: 0x80, 0x90: 0x80, 0x74: 0x84, 0x84: 0x84, 0x94: 0x84, 0xF0: 0x100,
    },
    # Tourian Mother Brain rooms (ts=26, 69): continue floor girder under arena floor
    26: {0xD7: 0xE7, 0xD8: 0xE8, 0xD9: 0xE9, 0xDA: 0xEA, 0xDB: 0xEB},
    69: {0xD7: 0xE7, 0xD8: 0xE8, 0xD9: 0xE9, 0xDA: 0xEA, 0xDB: 0xEB},
}

# Tilesets whose outer dark void (0x0050 / 0x0051) is intentional recessed framing
SKIP_TILESETS_ON_VOID = {27, 42, 38, 48, 77}


def resolve_hand(val: object, x: int) -> int:
    if isinstance(val, list):
        return int(val[x % len(val)])
    return int(val)


def make_unsized(file_path: Path, sym: str) -> bool:
    txt = file_path.read_text()
    new_txt, n = re.subn(rf"(\b{re.escape(sym)}\[)\d+(\])", r"\g<1>\g<2>", txt)
    if n > 0 and new_txt != txt:
        file_path.write_text(new_txt)
        return True
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dry-run", action="store_true", help="Analyze without writing files")
    args = ap.parse_args()

    syms = SymbolIndex()
    tilesets = parse_tilesets()
    rooms = parse_rooms()
    scrolls = parse_scrolls()
    clip_types = parse_clipdata_collision_types()

    # Pass 1: Build Nintendo interior adjacency models per tileset (BG1 and BG2)
    adj_bg1 = defaultdict(lambda: defaultdict(lambda: defaultdict(Counter)))
    adj_bg2 = defaultdict(lambda: defaultdict(lambda: defaultdict(Counter)))

    for area, _ in AREAS:
        for rid, r in rooms[area].items():
            ts = r["tileset"]
            w, h, bg1 = rle_decompress(syms.load_orig_bytes(r["pBg1Data"]))
            for y in range(2, h - 2):
                for x in range(2, w - 2):
                    m = bg1[y * w + x]
                    if m in FLAT_COMMON:
                        continue
                    if y > 2: adj_bg1[ts]["TOP"][m][bg1[(y - 1) * w + x]] += 1
                    if y < h - 3: adj_bg1[ts]["BOT"][m][bg1[(y + 1) * w + x]] += 1
                    if x > 2: adj_bg1[ts]["LEFT"][m][bg1[y * w + (x - 1)]] += 1
                    if x < w - 3: adj_bg1[ts]["RIGHT"][m][bg1[y * w + (x + 1)]] += 1

            if r["pBg2Data"] != "sBackgroundEmpty" and ("RLE_COMPRESSED" in r["bg2Prop"] or "DISABLE_TRANSPARENCY" in r["bg2Prop"]) and "CAN_SCROLL" not in r["bg2Prop"] and "MOVING" not in r["bg2Prop"]:
                w2, h2, bg2 = rle_decompress(syms.load_orig_bytes(r["pBg2Data"]))
                if (w2, h2) == (w, h):
                    for y in range(2, h - 2):
                        for x in range(2, w - 2):
                            m = bg2[y * w + x]
                            if m == 0:
                                continue
                            if y > 2: adj_bg2[ts]["TOP"][m][bg2[(y - 1) * w + x]] += 1
                            if y < h - 3: adj_bg2[ts]["BOT"][m][bg2[(y + 1) * w + x]] += 1
                            if x > 2: adj_bg2[ts]["LEFT"][m][bg2[y * w + (x - 1)]] += 1
                            if x < w - 3: adj_bg2[ts]["RIGHT"][m][bg2[y * w + (x + 1)]] += 1

    ts_renderers: Dict[int, TilesetRenderer] = {}

    def get_renderer(ts: int) -> TilesetRenderer:
        if ts not in ts_renderers:
            ts_renderers[ts] = TilesetRenderer(syms, tilesets[ts])
        return ts_renderers[ts]

    def pick_continuation(ts: int, sname: str, ie: str, oe: str, in_mt: int, cur_out: int, x: int, adj_table) -> Optional[int]:
        ts_r = get_renderer(ts)
        # Tier 1: Hand-verified rules
        if sname == "TOP" and ts in HAND_TOP_RULES and in_mt in HAND_TOP_RULES[ts]:
            return resolve_hand(HAND_TOP_RULES[ts][in_mt], x)
        if sname == "BOT" and ts in HAND_BOT_RULES and in_mt in HAND_BOT_RULES[ts]:
            return resolve_hand(HAND_BOT_RULES[ts][in_mt], x)

        # Tier 2: Nintendo interior co-occurrence
        cnts = adj_table[ts][sname].get(in_mt, Counter())
        tot = sum(cnts.values())
        painted_items = [(k, v) for k, v in cnts.items() if k >= 0x60 and k not in FLAT_COMMON]
        painted_tot = sum(v for _, v in painted_items)

        cur_err = seam_error(ts_r, in_mt, cur_out, ie, oe)

        if tot >= 1:
            # If interior rooms predominantly leave this edge blank/flat, it's an intentional finished edge!
            if tot >= 3 and (painted_tot / tot) < 0.45:
                return None
            if painted_items:
                # Consider top 5 painted interior continuations by frequency; pick best seam match
                painted_items.sort(key=lambda kv: -kv[1])
                top_cands = painted_items[:5]
                best_mt, best_score = None, 1e9
                for cand, cnt in top_cands:
                    if cand >= ts_r.num_metatiles:
                        continue
                    _, _, is_flat = ts_r.get_mt(cand)
                    if is_flat:
                        continue
                    err = seam_error(ts_r, in_mt, cand, ie, oe)
                    # Slight preference for higher frequency when seam errors are close
                    freq_bonus = -5.0 * (cnt / painted_tot)
                    score = err + freq_bonus
                    if score < best_score:
                        best_score = score
                        best_mt = cand
                if best_mt is not None:
                    best_err = seam_error(ts_r, in_mt, best_mt, ie, oe)
                    top_freq = painted_items[0][1] / tot
                    if best_err < cur_err * 0.88 or (top_freq >= 0.55 and best_err <= cur_err + 12.0):
                        return best_mt
                return None

        # Tier 3: Tile never appeared away from room border -> check tileset grid neighbor & self-repeat
        # Restrict LEFT/RIGHT to non-corner tiles only (skip if tile is a top/bottom corner)
        if in_mt < 0x60:
            return None
        if sname in ("LEFT", "RIGHT"):
            return None
        else:
            delta = {"TOP": -0x10, "BOT": 0x10}[sname]
            grid_cands = [in_mt + delta, in_mt]
        best_mt, best_err = None, 1e9
        for cand in grid_cands:
            if cand < 0x60 or cand >= ts_r.num_metatiles or cand in FLAT_COMMON:
                continue
            _, cm, is_flat = ts_r.get_mt(cand)
            if is_flat or not cm.any():
                continue
            err = seam_error(ts_r, in_mt, cand, ie, oe)
            if err < best_err:
                best_err = err
                best_mt = cand
        if best_mt is not None and best_err < cur_err * 0.70 and best_err <= 45.0:
            return best_mt
        return None

    dirs = [
        (0, 1, "TOP", "top", "bot"),
        (0, -1, "BOT", "bot", "top"),
        (1, 0, "LEFT", "left", "right"),
        (-1, 0, "RIGHT", "right", "left"),
    ]

    total_rooms_mod = 0
    total_bg1_tiles = 0
    total_bg2_tiles = 0
    total_bytes_delta = 0
    area_counts = Counter()

    for area, _ in AREAS:
        hdr_path = ROOT / f"include/data/rooms/{area}_rooms_data.h"
        for rid, r in sorted(rooms[area].items()):
            ts = r["tileset"]
            ts_r = get_renderer(ts)
            sym_bg1 = r["pBg1Data"]
            raw_bg1 = syms.load_orig_bytes(sym_bg1)
            w, h, bg1 = rle_decompress(raw_bg1)
            orig_bg1 = list(bg1)
            _, _, clip = rle_decompress(syms.load_orig_bytes(r["pClipData"]))

            gba_vis, nds_vis = compute_visibility_masks(w, h, scrolls[area].get(rid, []))
            uncov = nds_vis & (~gba_vis)

            # First pass: extend uncovered tiles directly adjacent to gba_vis
            bg1_changed = 0
            placed_coords = []
            for y in range(h):
                for x in range(w):
                    if not uncov[y, x]:
                        continue
                    cur = bg1[y * w + x]
                    # Fill 0x005F, or 0x0000 when solid clip (behind visually painted solid neighbor)
                    if cur != 0x005F:
                        if not (cur == 0x0000 and clip[y * w + x] < len(clip_types) and clip_types[clip[y * w + x]] == 1):
                            continue

                    # Check adjoining gba_vis neighbors (prefer vertical TOP/BOT before LEFT/RIGHT at corners)
                    chosen = None
                    for dx, dy, sname, ie, oe in dirs:
                        nx, ny = x + dx, y + dy
                        if 0 <= nx < w and 0 <= ny < h and gba_vis[ny, nx]:
                            in_mt = orig_bg1[ny * w + nx]
                            if in_mt == 0x0000:
                                # Existing Norfair rule: if y=h-3 is air 0x00 and y=h-2 is 0x5F, keep open chasm!
                                if sname == "BOT" and y == h - 2 and clip[y * w + x] == 0:
                                    chosen = 0x0000
                                    break
                                continue
                            if in_mt in FLAT_COMMON:
                                continue
                            # Check if hand rule applies OR seam is abrupt
                            has_hand = (sname == "TOP" and ts in HAND_TOP_RULES and in_mt in HAND_TOP_RULES[ts]) or (
                                sname == "BOT" and ts in HAND_BOT_RULES and in_mt in HAND_BOT_RULES[ts]
                            )
                            if not has_hand and not seam_is_abrupt(ts_r, in_mt, cur, ie, oe):
                                continue
                            cand = pick_continuation(ts, sname, ie, oe, in_mt, cur, x, adj_bg1)
                            if cand is not None and cand != cur:
                                chosen = (cand, sname, ie, oe)
                                break
                    if chosen is not None:
                        if isinstance(chosen, int):
                            bg1[y * w + x] = chosen
                            bg1_changed += 1
                        else:
                            cand, sname, ie, oe = chosen
                            bg1[y * w + x] = cand
                            bg1_changed += 1
                            placed_coords.append((x, y, cand, sname, ie, oe))

            # Second pass: propagate into outermost shake ring (y=0, y=h-1, x=0, x=w-1) where still 0x5F
            for x, y, mt, sname, ie, oe in placed_coords:
                if ts in (26, 69) and sname == "BOT" and mt in (0xE7, 0xE8, 0xE9, 0xEA, 0xEB):
                    continue
                ox, oy = x, y
                if sname == "TOP" and y == 1: oy = 0
                elif sname == "BOT" and y == h - 2: oy = h - 1
                elif sname == "LEFT" and x == 1: ox = 0
                elif sname == "RIGHT" and x == w - 2: ox = w - 1
                else: continue
                if not gba_vis[oy, ox] and bg1[oy * w + ox] == 0x005F:
                    if seam_is_abrupt(ts_r, mt, 0x005F, ie, oe):
                        c2 = pick_continuation(ts, sname, ie, oe, mt, 0x005F, ox, adj_bg1)
                        if c2 is not None and c2 != 0x005F:
                            bg1[oy * w + ox] = c2
                        else:
                            bg1[oy * w + ox] = mt

            # Strict immutability assertion: ZERO tiles inside gba_vis may be modified!
            for y in range(h):
                for x in range(w):
                    if gba_vis[y, x]:
                        assert bg1[y * w + x] == orig_bg1[y * w + x], f"BUG: modified GBA tile in {area}:{rid} at ({x},{y})!"

            # BG2 extension (non-scrolling RLE BG2)
            bg2_changed = 0
            sym_bg2 = r["pBg2Data"]
            raw_bg2 = None
            bg2 = None
            if sym_bg2 != "sBackgroundEmpty" and ("RLE_COMPRESSED" in r["bg2Prop"] or "DISABLE_TRANSPARENCY" in r["bg2Prop"]) and "CAN_SCROLL" not in r["bg2Prop"] and "MOVING" not in r["bg2Prop"]:
                raw_bg2 = syms.load_orig_bytes(sym_bg2)
                w2, h2, bg2 = rle_decompress(raw_bg2)
                if (w2, h2) == (w, h):
                    orig_bg2 = list(bg2)
                    for y in range(h):
                        for x in range(w):
                            if not uncov[y, x] or bg2[y * w + x] != 0:
                                continue
                            # Skip if BG1 at (x,y) is completely opaque
                            _, m1, _ = ts_r.get_mt(bg1[y * w + x])
                            if m1.all():
                                continue
                            for dx, dy, sname, ie, oe in dirs:
                                nx, ny = x + dx, y + dy
                                if 0 <= nx < w and 0 <= ny < h and gba_vis[ny, nx]:
                                    in2 = orig_bg2[ny * w + nx]
                                    if in2 == 0:
                                        continue
                                    if not seam_is_abrupt(ts_r, in2, 0, ie, oe):
                                        continue
                                    cand = pick_continuation(ts, sname, ie, oe, in2, 0, x, adj_bg2)
                                    if cand is not None and cand != 0:
                                        bg2[y * w + x] = cand
                                        bg2_changed += 1
                                        break
                    for y in range(h):
                        for x in range(w):
                            if gba_vis[y, x]:
                                assert bg2[y * w + x] == orig_bg2[y * w + x]

            if bg1_changed > 0 or bg2_changed > 0:
                total_rooms_mod += 1
                total_bg1_tiles += bg1_changed
                total_bg2_tiles += bg2_changed
                area_counts[area] += 1

                if bg1_changed > 0:
                    comp1 = rle_compress(w, h, bg1)
                    assert rle_decompress(comp1) == (w, h, bg1)
                    total_bytes_delta += len(comp1) - len(raw_bg1)
                    if not args.dry_run:
                        _, rel1, c_path1 = syms.syms[sym_bg1]
                        inc1 = ROOT / "port/include/extracted" / rel1
                        inc1.parent.mkdir(parents=True, exist_ok=True)
                        inc1.write_text(",".join(f"{b}u" for b in comp1))
                        make_unsized(c_path1, sym_bg1)
                        make_unsized(hdr_path, sym_bg1)

                if bg2_changed > 0 and bg2 is not None and raw_bg2 is not None:
                    comp2 = rle_compress(w, h, bg2)
                    assert rle_decompress(comp2) == (w, h, bg2)
                    total_bytes_delta += len(comp2) - len(raw_bg2)
                    if not args.dry_run:
                        _, rel2, c_path2 = syms.syms[sym_bg2]
                        inc2 = ROOT / "port/include/extracted" / rel2
                        inc2.parent.mkdir(parents=True, exist_ok=True)
                        inc2.write_text(",".join(f"{b}u" for b in comp2))
                        make_unsized(c_path2, sym_bg2)
                        make_unsized(hdr_path, sym_bg2)

    print(f"=== {'DRY RUN' if args.dry_run else 'APPLIED'} SUMMARY ===")
    for area, _ in AREAS:
        print(f"  {area:10s}: {area_counts[area]:3d}/{len(rooms[area]):3d} rooms updated")
    print(f"  TOTAL     : {total_rooms_mod:3d}/315 rooms updated")
    print(f"  BG1 tiles : {total_bg1_tiles} border tiles extended")
    print(f"  BG2 tiles : {total_bg2_tiles} border tiles extended")
    print(f"  Net RLE Δ : {total_bytes_delta:+d} bytes ({total_bytes_delta / 1024:.1f} KB)")


if __name__ == "__main__":
    main()
