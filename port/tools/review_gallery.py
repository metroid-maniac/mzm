#!/usr/bin/env python3
"""
Offline full-game room & cutscene renderer + interactive local HTML review gallery
for Metroid: Zero Mission NDS 256x192 viewport verification.

Usage:
    # Render all 315 rooms + scan cutscenes and launch local review gallery:
    python3 port/tools/review_gallery.py --serve

    # Render only (no server), print triage summary:
    python3 port/tools/review_gallery.py --render-only

    # Fast re-render of a single area or room after edits:
    python3 port/tools/review_gallery.py --area norfair --force --render-only
    python3 port/tools/review_gallery.py --room brinstar_0 --force --render-only

    # Serve existing rendered cache immediately:
    python3 port/tools/review_gallery.py --serve --no-render
"""

import argparse
import http.server
import json
import mimetypes
import os
import re
import socketserver
import struct
import sys
import time
import urllib.parse
from collections import defaultdict
from pathlib import Path
from typing import Dict, List, Optional, Tuple

import numpy as np
from PIL import Image

# Import shared helpers from audit_budgets.py
sys.path.insert(0, str(Path(__file__).resolve().parent))
import audit_budgets as ab

ROOT = ab.ROOT
CACHE_DIR = Path(__file__).resolve().parent / ".review_cache"
AUDIT_JSON = Path(__file__).resolve().parent / "viewport_audit.json"
VIEWPORT_ASSETS_DIR = ROOT / "port/assets/viewport_256x192"

FLAT_COMMON = {0x0000, 0x0050, 0x0051, 0x005F}


def decompress_lz77(data: bytes) -> bytes:
    if not data or data[0] != 0x10:
        return data
    size = data[1] | (data[2] << 8) | (data[3] << 16)
    out = bytearray()
    pos = 4
    while len(out) < size and pos < len(data):
        flags = data[pos]
        pos += 1
        for bit in range(7, -1, -1):
            if len(out) >= size or pos >= len(data):
                break
            if flags & (1 << bit):
                if pos + 1 >= len(data):
                    break
                b1, b2 = data[pos], data[pos + 1]
                pos += 2
                length = ((b1 >> 4) & 0xF) + 3
                disp = (((b1 & 0xF) << 8) | b2) + 1
                for _ in range(length):
                    out.append(out[-disp])
            else:
                out.append(data[pos])
                pos += 1
    return bytes(out[:size])


def rle_decompress(raw: bytes) -> Tuple[int, int, List[int]]:
    w, h = raw[0], raw[1]
    out = [0] * (w * h)
    pos = 2
    for shift in (0, 8):
        num_bytes = raw[pos]
        pos += 1
        idx = 0
        while pos < len(raw):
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
                            if idx < len(out):
                                out[idx] |= b << shift
                            idx += 1
                    else:
                        idx += cnt
                else:
                    for _ in range(val):
                        b = raw[pos]
                        pos += 1
                        if idx < len(out):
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
                            if idx < len(out):
                                out[idx] |= b << shift
                            idx += 1
                    else:
                        idx += cnt
                else:
                    for _ in range(val):
                        b = raw[pos]
                        pos += 1
                        if idx < len(out):
                            out[idx] |= b << shift
                        idx += 1
    return w, h, out


def bgr555_to_rgb(pal_bytes: bytes) -> np.ndarray:
    vals = struct.unpack(f"<{len(pal_bytes) // 2}H", pal_bytes)
    rgb = np.zeros((len(vals), 3), dtype=np.uint8)
    for i, c in enumerate(vals):
        r = (c & 0x1F) << 3
        g = ((c >> 5) & 0x1F) << 3
        b = ((c >> 10) & 0x1F) << 3
        rgb[i] = (r | (r >> 5), g | (g >> 5), b | (b >> 5))
    return rgb


def decode_4bpp_tiles(raw: bytes) -> np.ndarray:
    n = len(raw) // 32
    arr = np.frombuffer(raw[: n * 32], dtype=np.uint8).reshape(n, 8, 4)
    out = np.empty((n, 8, 8), dtype=np.uint8)
    out[:, :, 0::2] = arr & 0xF
    out[:, :, 1::2] = (arr >> 4) & 0xF
    return out


def parse_scrolls() -> Dict[str, Dict[int, List[dict]]]:
    res: Dict[str, Dict[int, List[dict]]] = {a: {} for a, _ in ab.AREAS}
    pat = re.compile(r"const u8 s(\w+)_(\d+)_Scrolls\[[^\]]*\]\s*=\s*\{([^}]+)\};", re.S)
    for area, _ in ab.AREAS:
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
                        vals.append(255)
                if len(vals) < 2:
                    continue
                room_id, n_scrolls = vals[0], vals[1]
                scrolls = []
                pos = 2
                for _ in range(n_scrolls):
                    if pos + 7 >= len(vals):
                        break
                    scrolls.append({
                        "xStart": vals[pos],
                        "xEnd": vals[pos + 1],
                        "yStart": vals[pos + 2],
                        "yEnd": vals[pos + 3],
                    })
                    pos += 8
                res[area][room_id] = scrolls
    return res


class FullTilesetRenderer:
    """Renders BG1/BG2/BG0 metatiles AND BG3 8x8 tilemaps accurately."""

    def __init__(self, loader: ab.AssetLoader, ts_entry: dict, nds: bool = True):
        self.pal = np.zeros((256, 3), dtype=np.uint8)
        cpal, _ = loader.load_bytes("sCommonTilesPal", nds=nds)
        dpal, _ = loader.load_bytes("sDoorTransitionPal", nds=nds)
        c_rgb = bgr555_to_rgb(cpal + dpal[: 2 * 16 * 2])
        self.pal[: len(c_rgb)] = c_rgb

        ts_pal_bytes, _ = loader.load_bytes(ts_entry["pPalette"], nds=nds)
        ts_rgb = bgr555_to_rgb(ts_pal_bytes)
        n_copy = min(len(ts_rgb) - 16, 13 * 16)
        if n_copy > 0:
            self.pal[3 * 16 : 3 * 16 + n_copy] = ts_rgb[16 : 16 + n_copy]
        self.backdrop = tuple(int(x) for x in ts_rgb[0]) if len(ts_rgb) else (0, 0, 0)

        vram = bytearray(0x10000)
        cgfx, _ = loader.load_bytes("sCommonTilesGfx", nds=nds)
        vram[0x4800 : 0x4800 + len(cgfx)] = cgfx

        tgfx_lz, _ = loader.load_bytes(ts_entry["pTileGraphics"], nds=nds)
        tgfx = decompress_lz77(tgfx_lz)
        end_t = min(0x10000, 0x5800 + len(tgfx))
        vram[0x5800:end_t] = tgfx[: end_t - 0x5800]

        bgfx_lz, _ = loader.load_bytes(ts_entry["pBackgroundGraphics"], nds=nds)
        bgfx = decompress_lz77(bgfx_lz)
        bg_start = max(0, 0xFDE0 - len(bgfx))
        vram[bg_start : bg_start + len(bgfx)] = bgfx[: 0xFDE0 - bg_start]
        # Tile 0x3FF relative to 0x8000 is cleared to 0
        vram[0xFFE0:0x10000] = b"\x00" * 0x20

        self.bg12_tiles = decode_4bpp_tiles(bytes(vram[0x4000:0xC000]))
        self.bg3_tiles = decode_4bpp_tiles(bytes(vram[0x8000:0x10000]))

        tm_raw, _ = loader.load_bytes(ts_entry["pTilemap"], nds=nds)
        self.metatiles = struct.unpack(f"<{(len(tm_raw) - 2) // 2}H", tm_raw[2:])
        self.num_metatiles = len(self.metatiles) // 4
        self._mt_cache: Dict[int, Tuple[np.ndarray, np.ndarray, bool]] = {}

    def get_mt(self, mt: int) -> Tuple[np.ndarray, np.ndarray, bool]:
        if mt not in self._mt_cache:
            rgb = np.zeros((16, 16, 3), dtype=np.uint8)
            mask = np.zeros((16, 16), dtype=bool)
            off = mt * 4
            if 0 <= off and off + 4 <= len(self.metatiles):
                for i, (dy, dx) in enumerate(((0, 0), (0, 8), (8, 0), (8, 8))):
                    e = self.metatiles[off + i]
                    tidx = e & 0x3FF
                    px = self.bg12_tiles[tidx] if tidx < len(self.bg12_tiles) else np.zeros((8, 8), dtype=np.uint8)
                    if (e >> 10) & 1:
                        px = px[:, ::-1]
                    if (e >> 11) & 1:
                        px = px[::-1, :]
                    bank = (e >> 12) & 0xF
                    rgb[dy : dy + 8, dx : dx + 8] = self.pal[bank * 16 + px]
                    mask[dy : dy + 8, dx : dx + 8] = px != 0
            is_flat = (not mask.any()) or (mask.all() and bool(np.all(rgb == rgb[0, 0])))
            self._mt_cache[mt] = (rgb, mask, is_flat)
        return self._mt_cache[mt]

    def render_bg3_tilemap(self, raw_bg3: bytes) -> Optional[np.ndarray]:
        if len(raw_bg3) < 8:
            return None
        size_code = raw_bg3[0]
        uncomp = decompress_lz77(raw_bg3[4:])
        if not uncomp:
            return None
        n_entries = len(uncomp) // 2
        entries = struct.unpack(f"<{n_entries}H", uncomp[: n_entries * 2])

        # GBA screenblock layout:
        # size 0: 32x32 (1024 entries -> 256x256)
        # size 1: 64x32 (2048 entries -> two 32x32 side-by-side -> 512x256)
        # size 2: 32x64 (2048 entries -> two 32x32 stacked -> 256x512)
        if size_code == 1 and n_entries >= 2048:
            tw, th = 64, 32
        elif size_code == 2 and n_entries >= 2048:
            tw, th = 32, 64
        else:
            tw, th = 32, 32

        img = np.zeros((th * 8, tw * 8, 3), dtype=np.uint8)
        img[:, :] = self.backdrop

        for ty in range(th):
            for tx in range(tw):
                if tw == 64:
                    sb = 1 if tx >= 32 else 0
                    idx = sb * 1024 + ty * 32 + (tx & 31)
                elif th == 64:
                    sb = 1 if ty >= 32 else 0
                    idx = sb * 1024 + (ty & 31) * 32 + tx
                else:
                    idx = ty * 32 + tx
                if idx >= len(entries):
                    continue
                e = entries[idx]
                tidx = e & 0x3FF
                px = self.bg3_tiles[tidx] if tidx < len(self.bg3_tiles) else np.zeros((8, 8), dtype=np.uint8)
                if (e >> 10) & 1:
                    px = px[:, ::-1]
                if (e >> 11) & 1:
                    px = px[::-1, :]
                bank = (e >> 12) & 0xF
                m = px != 0
                if m.any():
                    tile_rgb = self.pal[bank * 16 + px]
                    dst = img[ty * 8 : ty * 8 + 8, tx * 8 : tx * 8 + 8]
                    dst[m] = tile_rgb[m]
        return img


def composite_rle_layer(canvas: np.ndarray, ts: FullTilesetRenderer, w: int, h: int, grid: List[int], alpha: float = 1.0) -> None:
    for y in range(h):
        row_off = y * w
        py = y * 16
        for x in range(w):
            mt = grid[row_off + x]
            if mt == 0:
                continue
            rgb, mask, _ = ts.get_mt(mt)
            if not mask.any():
                continue
            dst = canvas[py : py + 16, x * 16 : x * 16 + 16]
            if alpha >= 0.99:
                dst[mask] = rgb[mask]
            else:
                dst[mask] = (dst[mask].astype(np.float32) * (1.0 - alpha) + rgb[mask].astype(np.float32) * alpha).astype(np.uint8)


def compute_room_triage(
    w: int,
    h: int,
    bg1_nds: List[int],
    bg1_gba: List[int],
    scrolls: List[dict],
    ts: FullTilesetRenderer,
) -> dict:
    diff_count = sum(1 for a, b in zip(bg1_nds, bg1_gba) if a != b)

    # Check outer NDS-exposed border (x=1, x=w-2, y=1, y=h-2) for flat/void tiles
    # directly adjacent to non-flat art inside the GBA viewport.
    exposed_void = 0
    void_coords = []

    def is_void(mt: int) -> bool:
        if mt in FLAT_COMMON:
            return True
        _, _, is_flat = ts.get_mt(mt)
        return is_flat

    # Top row y=1 adjacent to y=2
    if h >= 4:
        for x in range(2, w - 2):
            if is_void(bg1_nds[1 * w + x]) and not is_void(bg1_nds[2 * w + x]):
                exposed_void += 1
                if len(void_coords) < 12:
                    void_coords.append([x, 1])
        # Bottom row y=h-2 adjacent to y=h-3
        for x in range(2, w - 2):
            if is_void(bg1_nds[(h - 2) * w + x]) and not is_void(bg1_nds[(h - 3) * w + x]):
                exposed_void += 1
                if len(void_coords) < 12:
                    void_coords.append([x, h - 2])
    if w >= 4:
        for y in range(2, h - 2):
            if is_void(bg1_nds[y * w + 1]) and not is_void(bg1_nds[y * w + 2]):
                exposed_void += 1
                if len(void_coords) < 12:
                    void_coords.append([1, y])
            if is_void(bg1_nds[y * w + (w - 2)]) and not is_void(bg1_nds[y * w + (w - 3)]):
                exposed_void += 1
                if len(void_coords) < 12:
                    void_coords.append([w - 2, y])

    # Interior scroll-lock borders (1 tile outside each scroll bound)
    for sc in scrolls:
        xs, xe, ys, ye = sc["xStart"], sc["xEnd"], sc["yStart"], sc["yEnd"]
        if 1 <= ys - 1 < h - 1 and 0 <= ys < h:
            for x in range(max(1, xs), min(w - 1, xe + 1)):
                if is_void(bg1_nds[(ys - 1) * w + x]) and not is_void(bg1_nds[ys * w + x]):
                    exposed_void += 1
                    if len(void_coords) < 12:
                        void_coords.append([x, ys - 1])
        if 1 <= ye + 1 < h - 1 and 0 <= ye < h:
            for x in range(max(1, xs), min(w - 1, xe + 1)):
                if is_void(bg1_nds[(ye + 1) * w + x]) and not is_void(bg1_nds[ye * w + x]):
                    exposed_void += 1
                    if len(void_coords) < 12:
                        void_coords.append([x, ye + 1])

    return {
        "diff_count": diff_count,
        "exposed_void_count": exposed_void,
        "sample_void_coords": void_coords,
    }


def render_room_image(
    loader: ab.AssetLoader,
    ts: FullTilesetRenderer,
    room: dict,
    nds: bool,
) -> Tuple[Optional[Image.Image], int, int, List[int], Optional[List[int]]]:
    if room.get("bg1Prop") != "BG_PROP_RLE_COMPRESSED":
        return None, 0, 0, [], None

    bg1_raw, _ = loader.load_bytes(room["pBg1Data"], nds=nds)
    w, h, bg1_grid = rle_decompress(bg1_raw)
    canvas = np.zeros((h * 16, w * 16, 3), dtype=np.uint8)
    canvas[:, :] = ts.backdrop

    # BG3
    bg3_prop = room.get("bg3Prop", "BG_PROP_NONE")
    bg3_sym = room.get("pBg3Data", "NULL")
    if bg3_prop != "BG_PROP_NONE" and bg3_sym in loader.syms:
        bg3_raw, _ = loader.load_bytes(bg3_sym, nds=nds)
        bg3_img = ts.render_bg3_tilemap(bg3_raw)
        if bg3_img is not None:
            bh, bw, _ = bg3_img.shape
            # Tile BG3 across the room canvas
            for py in range(0, h * 16, bh):
                ch = min(bh, h * 16 - py)
                for px in range(0, w * 16, bw):
                    cw = min(bw, w * 16 - px)
                    canvas[py : py + ch, px : px + cw] = bg3_img[:ch, :cw]

    # BG2
    bg2_grid = None
    bg2_prop = room.get("bg2Prop", "BG_PROP_NONE")
    bg2_sym = room.get("pBg2Data", "NULL")
    if bg2_prop in ("BG_PROP_RLE_COMPRESSED", "BG_PROP_MOVING") and bg2_sym in loader.syms:
        bg2_raw, _ = loader.load_bytes(bg2_sym, nds=nds)
        w2, h2, bg2_grid = rle_decompress(bg2_raw)
        if w2 == w and h2 == h:
            composite_rle_layer(canvas, ts, w, h, bg2_grid, alpha=1.0)

    # BG1
    composite_rle_layer(canvas, ts, w, h, bg1_grid, alpha=1.0)

    # BG0 (semi-transparent foreground if RLE)
    bg0_prop = room.get("bg0Prop", "BG_PROP_NONE")
    bg0_sym = room.get("pBg0Data", "NULL")
    if bg0_prop == "BG_PROP_RLE_COMPRESSED" and bg0_sym in loader.syms:
        bg0_raw, _ = loader.load_bytes(bg0_sym, nds=nds)
        w0, h0, bg0_grid = rle_decompress(bg0_raw)
        if w0 == w and h0 == h:
            composite_rle_layer(canvas, ts, w, h, bg0_grid, alpha=0.65)

    return Image.fromarray(canvas, mode="RGB"), w, h, bg1_grid, bg2_grid


def scan_cutscene_assets() -> List[dict]:
    """Discover all 256x192 cutscene/escape/intro/ending/menu assets."""
    items = []
    if not VIEWPORT_ASSETS_DIR.exists():
        return items

    groups: Dict[str, dict] = {}
    for p in sorted(VIEWPORT_ASSETS_DIR.rglob("*.png")):
        rel = p.relative_to(VIEWPORT_ASSETS_DIR)
        category = rel.parts[0] if len(rel.parts) > 1 else "root_menus"
        stem = p.stem
        # Normalize base key by stripping _256xNNN, _orig_240xNNN, _borders
        m_nds = re.match(r"^(.+)_(\d+x\d+)$", stem)
        m_orig = re.match(r"^(.+)_orig_(\d+x\d+)$", stem)
        m_brd = re.match(r"^(.+)_borders$", stem)

        if m_orig:
            base = f"{category}/{m_orig.group(1)}"
            g = groups.setdefault(base, {"id": base, "category": category, "name": m_orig.group(1)})
            g["orig_path"] = str(rel)
            g["orig_dims"] = m_orig.group(2)
        elif m_brd:
            base = f"{category}/{m_brd.group(1)}"
            g = groups.setdefault(base, {"id": base, "category": category, "name": m_brd.group(1)})
            g["borders_path"] = str(rel)
        elif m_nds:
            base = f"{category}/{m_nds.group(1)}"
            g = groups.setdefault(base, {"id": base, "category": category, "name": m_nds.group(1)})
            g["nds_path"] = str(rel)
            g["nds_dims"] = m_nds.group(2)
        else:
            base = f"{category}/{stem}"
            g = groups.setdefault(base, {"id": base, "category": category, "name": stem})
            g["nds_path"] = str(rel)

    for key in sorted(groups.keys()):
        g = groups[key]
        # Determine actual pixel dimensions of main image
        main_rel = g.get("nds_path") or g.get("borders_path") or g.get("orig_path")
        if not main_rel:
            continue
        with Image.open(VIEWPORT_ASSETS_DIR / main_rel) as im:
            g["width"], g["height"] = im.size
        g["has_nds"] = "nds_path" in g
        g["has_orig"] = "orig_path" in g
        g["has_borders"] = "borders_path" in g
        items.append(g)
    return items


def build_cache(
    area_filter: Optional[str] = None,
    room_filter: Optional[str] = None,
    force: bool = False,
) -> dict:
    CACHE_DIR.mkdir(parents=True, exist_ok=True)
    rooms_img_dir = CACHE_DIR / "rooms"
    rooms_img_dir.mkdir(parents=True, exist_ok=True)
    manifest_path = CACHE_DIR / "manifest.json"

    loader = ab.AssetLoader()
    tilesets_meta = ab.parse_tilesets()
    all_rooms = ab.parse_rooms()
    scrolls_map = parse_scrolls()

    existing_rooms_by_id = {}
    if manifest_path.exists():
        try:
            old = json.loads(manifest_path.read_text())
            for r in old.get("rooms", []):
                existing_rooms_by_id[r["id"]] = r
        except Exception:
            pass

    ts_cache_nds: Dict[int, FullTilesetRenderer] = {}
    ts_cache_gba: Dict[int, FullTilesetRenderer] = {}

    def get_ts(ts_id: int, nds: bool) -> FullTilesetRenderer:
        cache = ts_cache_nds if nds else ts_cache_gba
        if ts_id not in cache:
            cache[ts_id] = FullTilesetRenderer(loader, tilesets_meta[ts_id], nds=nds)
        return cache[ts_id]

    t0 = time.time()
    rendered_count = 0
    skipped_count = 0
    room_entries = []

    for area, area_rooms in all_rooms.items():
        for rid, room in sorted(area_rooms.items()):
            room_key = f"{area}_{rid}"
            if area_filter and area != area_filter:
                if room_key in existing_rooms_by_id:
                    room_entries.append(existing_rooms_by_id[room_key])
                continue
            if room_filter and room_key != room_filter:
                if room_key in existing_rooms_by_id:
                    room_entries.append(existing_rooms_by_id[room_key])
                continue

            nds_png = rooms_img_dir / f"{room_key}_nds.png"
            gba_png = rooms_img_dir / f"{room_key}_gba.png"

            if not force and nds_png.exists() and room_key in existing_rooms_by_id:
                room_entries.append(existing_rooms_by_id[room_key])
                skipped_count += 1
                continue

            ts_id = room["tileset"]
            ts_nds = get_ts(ts_id, nds=True)
            img_nds, w, h, bg1_nds, bg2_nds = render_room_image(loader, ts_nds, room, nds=True)
            if img_nds is None:
                continue

            # Check whether any layer differs between GBA and NDS
            _, bg1_ovr = loader.load_bytes(room["pBg1Data"], nds=True)
            bg2_ovr = room.get("pBg2Data") in loader.syms and loader.load_bytes(room["pBg2Data"], nds=True)[1]
            bg3_ovr = room.get("pBg3Data") in loader.syms and loader.load_bytes(room["pBg3Data"], nds=True)[1]
            ts_ovr = (
                loader.load_bytes(tilesets_meta[ts_id]["pTileGraphics"], nds=True)[1]
                or loader.load_bytes(tilesets_meta[ts_id]["pTilemap"], nds=True)[1]
                or loader.load_bytes(tilesets_meta[ts_id]["pBackgroundGraphics"], nds=True)[1]
            )
            has_any_ovr = bg1_ovr or bg2_ovr or bg3_ovr or ts_ovr

            img_nds.save(nds_png, optimize=False)

            bg1_gba_raw, _ = loader.load_bytes(room["pBg1Data"], nds=False)
            _, _, bg1_gba = rle_decompress(bg1_gba_raw)

            if has_any_ovr:
                ts_gba = get_ts(ts_id, nds=False)
                img_gba, _, _, _, _ = render_room_image(loader, ts_gba, room, nds=False)
                if img_gba is not None:
                    img_gba.save(gba_png, optimize=False)
            elif gba_png.exists():
                gba_png.unlink()

            sc = scrolls_map.get(area, {}).get(rid, [])
            triage = compute_room_triage(w, h, bg1_nds, bg1_gba, sc, ts_nds)

            room_entries.append({
                "id": room_key,
                "area": area,
                "room_id": rid,
                "tileset": ts_id,
                "width": w,
                "height": h,
                "scrolls": sc,
                "bg1_override": bg1_ovr,
                "bg2_override": bg2_ovr,
                "bg3_override": bg3_ovr,
                "has_gba_diff": has_any_ovr,
                "nds_img": f"/img/rooms/{room_key}_nds.png",
                "gba_img": f"/img/rooms/{room_key}_gba.png" if has_any_ovr else f"/img/rooms/{room_key}_nds.png",
                "diff_count": triage["diff_count"],
                "exposed_void_count": triage["exposed_void_count"],
                "sample_void_coords": triage["sample_void_coords"],
            })
            rendered_count += 1

    cutscenes = scan_cutscene_assets()
    rom_budget = ab.audit_roms()
    ts_budgets = ab.audit_tilesets(loader)

    manifest = {
        "generated_at": time.strftime("%Y-%m-%d %H:%M:%S"),
        "rooms": room_entries,
        "cutscenes": cutscenes,
        "rom_budget": rom_budget,
        "tileset_budgets": ts_budgets,
    }
    manifest_path.write_text(json.dumps(manifest, indent=2))
    elapsed = time.time() - t0
    print(f"Rendered {rendered_count} rooms (reused {skipped_count} cached), found {len(cutscenes)} cutscene/menu assets in {elapsed:.1f}s.")
    return manifest


def load_audit_state() -> dict:
    if AUDIT_JSON.exists():
        try:
            return json.loads(AUDIT_JSON.read_text())
        except Exception:
            pass
    return {"rooms": {}, "cutscenes": {}}


def save_audit_state(data: dict) -> None:
    AUDIT_JSON.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n")


GALLERY_HTML = r"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>MZM NDS 256×192 Viewport Review Gallery</title>
<style>
  :root {
    --bg: #11141a; --panel: #1a1f29; --panel2: #232a37; --border: #2f3849;
    --text: #e6edf3; --muted: #8b949e; --accent: #58a6ff;
    --ok: #3fb950; --warn: #d29922; --bad: #f85149; --purple: #bc8cff;
  }
  * { box-sizing: border-box; }
  body { margin: 0; font-family: system-ui, -apple-system, sans-serif; background: var(--bg); color: var(--text); height: 100vh; display: flex; flex-direction: column; overflow: hidden; }
  header { display: flex; align-items: center; gap: 14px; padding: 8px 14px; background: var(--panel); border-bottom: 1px solid var(--border); flex-shrink: 0; }
  header h1 { font-size: 15px; margin: 0; white-space: nowrap; }
  .tabs { display: flex; gap: 6px; }
  .tab { background: var(--panel2); border: 1px solid var(--border); color: var(--text); padding: 5px 11px; border-radius: 5px; cursor: pointer; font-size: 12px; }
  .tab.active { background: var(--accent); color: #000; font-weight: 600; border-color: var(--accent); }
  .stats { margin-left: auto; font-size: 12px; color: var(--muted); display: flex; gap: 14px; align-items: center; }
  .badge { padding: 2px 7px; border-radius: 10px; font-size: 11px; font-weight: 600; }
  .b-ok { background: rgba(63,185,80,.2); color: var(--ok); }
  .b-warn { background: rgba(210,153,34,.2); color: var(--warn); }
  .b-bad { background: rgba(248,81,73,.2); color: var(--bad); }
  .b-purple { background: rgba(188,140,255,.2); color: var(--purple); }
  .b-muted { background: var(--panel2); color: var(--muted); }

  main { flex: 1; display: flex; min-height: 0; }
  .sidebar { width: 310px; background: var(--panel); border-right: 1px solid var(--border); display: flex; flex-direction: column; flex-shrink: 0; }
  .filters { padding: 10px; border-bottom: 1px solid var(--border); display: grid; grid-template-columns: 1fr 1fr; gap: 6px; }
  .filters select, .filters input { background: var(--panel2); color: var(--text); border: 1px solid var(--border); border-radius: 4px; padding: 5px 6px; font-size: 12px; width: 100%; }
  .filters .full { grid-column: 1 / -1; }
  .item-list { flex: 1; overflow-y: auto; padding: 4px; }
  .item-row { display: flex; align-items: center; justify-content: space-between; padding: 6px 8px; border-radius: 4px; cursor: pointer; font-size: 12px; border: 1px solid transparent; margin-bottom: 2px; }
  .item-row:hover { background: var(--panel2); }
  .item-row.selected { background: #1f3352; border-color: var(--accent); }
  .item-meta { color: var(--muted); font-size: 11px; }

  .viewer { flex: 1; display: flex; flex-direction: column; min-width: 0; }
  .toolbar { display: flex; flex-wrap: wrap; align-items: center; gap: 8px; padding: 8px 12px; background: var(--panel); border-bottom: 1px solid var(--border); font-size: 12px; }
  .toolbar button, .toolbar select { background: var(--panel2); color: var(--text); border: 1px solid var(--border); border-radius: 4px; padding: 4px 9px; cursor: pointer; font-size: 12px; }
  .toolbar button.active { background: var(--accent); color: #000; border-color: var(--accent); font-weight: 600; }
  .toolbar .sep { width: 1px; height: 18px; background: var(--border); margin: 0 2px; }

  .canvas-wrap { flex: 1; overflow: auto; position: relative; background: #090b0f; padding: 16px; display: flex; align-items: flex-start; justify-content: flex-start; }
  .stage { position: relative; display: inline-block; line-height: 0; cursor: crosshair; }
  .stage img { image-rendering: pixelated; display: block; user-select: none; }
  .stage canvas { position: absolute; top: 0; left: 0; pointer-events: none; }

  .inspector { width: 320px; background: var(--panel); border-left: 1px solid var(--border); display: flex; flex-direction: column; flex-shrink: 0; padding: 12px; overflow-y: auto; gap: 12px; font-size: 12px; }
  .inspector h3 { margin: 0 0 6px 0; font-size: 13px; color: var(--accent); }
  .status-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 6px; }
  .status-btn { padding: 6px 8px; border-radius: 4px; border: 1px solid var(--border); background: var(--panel2); color: var(--text); cursor: pointer; font-size: 11px; text-align: left; }
  .status-btn.active { border-width: 2px; font-weight: 700; }
  .status-btn[data-st="approved"].active { border-color: var(--ok); color: var(--ok); }
  .status-btn[data-st="needs_tilemap"].active { border-color: var(--warn); color: var(--warn); }
  .status-btn[data-st="needs_tileset"].active { border-color: var(--bad); color: var(--bad); }
  .status-btn[data-st="bg3_issue"].active { border-color: var(--purple); color: var(--purple); }
  .status-btn[data-st="live_check"].active { border-color: var(--accent); color: var(--accent); }
  textarea { width: 100%; min-height: 70px; background: var(--panel2); color: var(--text); border: 1px solid var(--border); border-radius: 4px; padding: 6px; font-family: inherit; font-size: 12px; resize: vertical; }
  .pin-list { display: flex; flex-direction: column; gap: 6px; }
  .pin-card { background: var(--panel2); border: 1px solid var(--border); border-radius: 4px; padding: 6px 8px; }
  .pin-head { display: flex; justify-content: space-between; align-items: center; font-family: monospace; font-size: 11px; color: var(--warn); margin-bottom: 4px; }
  .pin-del { background: none; border: none; color: var(--bad); cursor: pointer; font-weight: bold; }
  .pin-note { width: 100%; background: var(--bg); color: var(--text); border: 1px solid var(--border); border-radius: 3px; padding: 3px 5px; font-size: 11px; }
  .budget-view { flex: 1; overflow: auto; padding: 18px; }
  table { border-collapse: collapse; width: 100%; font-size: 12px; margin-bottom: 20px; }
  th, td { border: 1px solid var(--border); padding: 6px 8px; text-align: left; }
  th { background: var(--panel2); position: sticky; top: 0; }
  .mono { font-family: monospace; }
  .kbd { background: var(--panel2); border: 1px solid var(--border); border-radius: 3px; padding: 0 4px; font-size: 10px; font-family: monospace; }
</style>
</head>
<body>
<header>
  <h1>MZM NDS 256×192 Review Gallery</h1>
  <div class="tabs">
    <button class="tab active" data-tab="rooms">Rooms</button>
    <button class="tab" data-tab="cutscenes">Cutscenes & Menus</button>
    <button class="tab" data-tab="budgets">ROM & Tileset Budgets</button>
  </div>
  <div class="stats" id="headerStats">Loading...</div>
</header>

<main id="mainRooms">
  <aside class="sidebar">
    <div class="filters" id="roomFilters">
      <select id="fArea"><option value="">All Areas</option></select>
      <select id="fTileset"><option value="">All Tilesets</option></select>
      <select id="fStatus">
        <option value="">All Statuses</option>
        <option value="unreviewed">Unreviewed</option>
        <option value="flagged">Any Flagged</option>
        <option value="needs_tilemap">Needs Tilemap</option>
        <option value="needs_tileset">Needs Tileset</option>
        <option value="bg3_issue">BG3 Issue</option>
        <option value="live_check">Live Check</option>
        <option value="approved">Approved</option>
      </select>
      <select id="fSort">
        <option value="void_desc">Sort: Auto-Flagged</option>
        <option value="id">Sort: Area / Room</option>
        <option value="tileset">Sort: Tileset</option>
        <option value="diff_desc">Sort: NDS Edits</option>
      </select>
      <input id="fSearch" class="full" placeholder="Search room or note...">
    </div>
    <div class="item-list" id="itemList"></div>
  </aside>

  <section class="viewer">
    <div class="toolbar">
      <button id="btnPrev" title="Left Arrow">◀ Prev</button>
      <button id="btnNext" title="Right Arrow">Next ▶</button>
      <button id="btnReload" title="Reload manifest & images from disk">↻ Reload</button>
      <div class="sep"></div>
      <button id="btnBefore" title="Toggle GBA vs NDS (B)">Showing: NDS (B)</button>
      <button id="btnOverlay" class="active" title="Toggle Viewport Bounds (O)">Viewport Overlay (O)</button>
      <button id="btnGrid" title="Toggle 16x16 Tile Grid (G)">Tile Grid (G)</button>
      <button id="btnPins" class="active" title="Toggle Pins (P)">Pins (P)</button>
      <div class="sep"></div>
      <label>Zoom:
        <select id="selZoom">
          <option value="1">1×</option>
          <option value="2" selected>2×</option>
          <option value="3">3×</option>
        </select>
      </label>
      <span id="hoverInfo" class="mono" style="margin-left:auto;color:var(--muted);">Click image to drop a pin</span>
    </div>
    <div class="canvas-wrap" id="canvasWrap">
      <div class="stage" id="stage">
        <img id="roomImg" alt="">
        <canvas id="overlayCanvas"></canvas>
      </div>
    </div>
  </section>

  <aside class="inspector" id="inspector">
    <div>
      <h3 id="insTitle">—</h3>
      <div id="insMeta" class="item-meta"></div>
    </div>
    <div>
      <h3>Review Status</h3>
      <div class="status-grid">
        <button class="status-btn" data-st="approved">✓ Approved <span class="kbd">A</span></button>
        <button class="status-btn" data-st="needs_tilemap">✎ Tilemap Edit</button>
        <button class="status-btn" data-st="needs_tileset">✦ New Tiles</button>
        <button class="status-btn" data-st="bg3_issue">▦ BG3 Issue</button>
        <button class="status-btn" data-st="live_check">▶ Live Check</button>
        <button class="status-btn" data-st="">↺ Clear</button>
      </div>
    </div>
    <div>
      <h3>Notes</h3>
      <textarea id="insNotes" placeholder="Describe what needs fixing (auto-saved)..."></textarea>
    </div>
    <div>
      <h3>Pinned Coordinates (<span id="pinCount">0</span>)</h3>
      <div class="item-meta" style="margin-bottom:6px;">Click anywhere on the image to record exact tile/pixel coordinates.</div>
      <div class="pin-list" id="pinList"></div>
    </div>
  </aside>
</main>

<main id="mainBudgets" style="display:none;">
  <div class="budget-view" id="budgetView"></div>
</main>

<script>
let STATE = null;
let AUDIT = { rooms: {}, cutscenes: {} };
let MODE = "rooms"; // "rooms" | "cutscenes"
let FILTERED = [];
let CUR_IDX = 0;
let SHOW_GBA = false;
let SHOW_OVERLAY = true;
let SHOW_GRID = false;
let SHOW_PINS = true;
let ZOOM = 2;

const STATUS_BADGE = {
  approved: ["OK", "b-ok"],
  needs_tilemap: ["MAP", "b-warn"],
  needs_tileset: ["TILE", "b-bad"],
  bg3_issue: ["BG3", "b-purple"],
  live_check: ["LIVE", "b-muted"],
};

async function init() {
  const res = await fetch("/api/state");
  const data = await res.json();
  STATE = data.manifest;
  AUDIT = data.audit || { rooms: {}, cutscenes: {} };
  if (!AUDIT.rooms) AUDIT.rooms = {};
  if (!AUDIT.cutscenes) AUDIT.cutscenes = {};

  populateFilters();
  renderHeaderStats();
  renderBudgetTab();
  applyFilters();
}

function populateFilters() {
  const areas = [...new Set(STATE.rooms.map(r => r.area))];
  const fArea = document.getElementById("fArea");
  fArea.innerHTML = '<option value="">All Areas</option>' + areas.map(a => `<option value="${a}">${a}</option>`).join("");

  const tsets = [...new Set(STATE.rooms.map(r => r.tileset))].sort((a,b) => a - b);
  const fTs = document.getElementById("fTileset");
  fTs.innerHTML = '<option value="">All Tilesets</option>' + tsets.map(t => `<option value="${t}">TS ${t}</option>`).join("");
}

function getAuditEntry(mode, id) {
  const bag = AUDIT[mode];
  if (!bag[id]) bag[id] = { status: "", notes: "", pins: [] };
  return bag[id];
}

let saveTimer = null;
function persistAudit() {
  clearTimeout(saveTimer);
  saveTimer = setTimeout(async () => {
    await fetch("/api/audit", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(AUDIT),
    });
    renderHeaderStats();
  }, 150);
}

function renderHeaderStats() {
  const rooms = STATE.rooms;
  let appr = 0, flag = 0;
  for (const r of rooms) {
    const st = (AUDIT.rooms[r.id] || {}).status || "";
    if (st === "approved") appr++;
    else if (st) flag++;
  }
  const nds = STATE.rom_budget.roms["mzm_nds.nds"];
  const dual = STATE.rom_budget.roms["mzm_dual.gba"];
  const ndsFree = nds && nds.exists ? `${(nds.free_under_8mb_file/1024).toFixed(1)} KB` : "N/A";
  const dualFree = dual && dual.exists ? `${(dual.free_under_8mb_used/1024).toFixed(1)} KB` : "N/A";
  document.getElementById("headerStats").innerHTML = `
    <span>Rooms: <b style="color:var(--ok)">${appr}</b>/${rooms.length} approved, <b style="color:var(--warn)">${flag}</b> flagged</span>
    <span>NDS free: <b>${ndsFree}</b> | Dual free: <b>${dualFree}</b></span>
  `;
}

function applyFilters() {
  const q = document.getElementById("fSearch").value.trim().toLowerCase();
  const fSt = document.getElementById("fStatus").value;
  const fArea = document.getElementById("fArea").value;
  const fTs = document.getElementById("fTileset").value;
  const fSort = document.getElementById("fSort").value;

  const src = MODE === "rooms" ? STATE.rooms : STATE.cutscenes;
  FILTERED = src.filter(item => {
    const a = AUDIT[MODE][item.id] || {};
    const st = a.status || "";
    if (MODE === "rooms") {
      if (fArea && item.area !== fArea) return false;
      if (fTs && String(item.tileset) !== fTs) return false;
    } else {
      if (fArea && item.category !== fArea) return false;
    }
    if (fSt === "unreviewed" && st !== "") return false;
    else if (fSt === "flagged" && (!st || st === "approved")) return false;
    else if (fSt && fSt !== "unreviewed" && fSt !== "flagged" && st !== fSt) return false;

    if (q) {
      const hay = `${item.id} ${a.notes || ""}`.toLowerCase();
      if (!hay.includes(q)) return false;
    }
    return true;
  });

  if (MODE === "rooms") {
    if (fSort === "void_desc") FILTERED.sort((a,b) => (b.exposed_void_count - a.exposed_void_count) || a.id.localeCompare(b.id));
    else if (fSort === "tileset") FILTERED.sort((a,b) => (a.tileset - b.tileset) || a.id.localeCompare(b.id));
    else if (fSort === "diff_desc") FILTERED.sort((a,b) => (b.diff_count - a.diff_count) || a.id.localeCompare(b.id));
    else FILTERED.sort((a,b) => a.area.localeCompare(b.area) || (a.room_id - b.room_id));
  }

  CUR_IDX = Math.min(CUR_IDX, Math.max(0, FILTERED.length - 1));
  renderSidebar();
  renderCurrent();
}

function renderSidebar() {
  const el = document.getElementById("itemList");
  el.innerHTML = FILTERED.map((item, idx) => {
    const a = AUDIT[MODE][item.id] || {};
    const st = a.status || "";
    const badge = STATUS_BADGE[st] ? `<span class="badge ${STATUS_BADGE[st][1]}">${STATUS_BADGE[st][0]}</span>` : "";
    const voidTag = MODE === "rooms" && item.exposed_void_count > 0
      ? `<span class="badge b-warn" title="Auto-flagged void/flat border tiles">${item.exposed_void_count}v</span>` : "";
    const sub = MODE === "rooms" ? `TS ${item.tileset} · ${item.width}×${item.height}` : `${item.width}×${item.height}`;
    return `<div class="item-row ${idx === CUR_IDX ? 'selected' : ''}" data-idx="${idx}">
      <div><div>${item.id}</div><div class="item-meta">${sub}</div></div>
      <div style="display:flex;gap:4px;align-items:center;">${voidTag}${badge}</div>
    </div>`;
  }).join("");
  el.querySelectorAll(".item-row").forEach(row => {
    row.onclick = () => { CUR_IDX = Number(row.dataset.idx); renderSidebar(); renderCurrent(); };
  });
}

function renderCurrent() {
  const item = FILTERED[CUR_IDX];
  const img = document.getElementById("roomImg");
  if (!item) {
    document.getElementById("insTitle").textContent = "No items match filter";
    img.src = "";
    return;
  }

  let src = "";
  const v = encodeURIComponent(STATE.generated_at || Date.now());
  if (MODE === "rooms") {
    src = (SHOW_GBA ? item.gba_img : item.nds_img) + "?v=" + v;
    const btn = document.getElementById("btnBefore");
    btn.textContent = SHOW_GBA
      ? (item.has_gba_diff ? "Showing: GBA Orig (B)" : "Showing: GBA (identical) (B)")
      : "Showing: NDS (B)";
  } else {
    const rel = (SHOW_GBA && item.orig_path) ? item.orig_path : (item.nds_path || item.borders_path || item.orig_path);
    src = "/img/cutscenes/" + rel + "?v=" + v;
  }

  img.onload = () => {
    img.style.width = (img.naturalWidth * ZOOM) + "px";
    img.style.height = (img.naturalHeight * ZOOM) + "px";
    drawOverlay();
  };
  img.src = src;

  document.getElementById("insTitle").textContent = item.id;
  if (MODE === "rooms") {
    document.getElementById("insMeta").innerHTML = `
      Area: <b>${item.area}</b> · Room: <b>${item.room_id}</b> · Tileset: <b>TS ${item.tileset}</b><br>
      Size: <b>${item.width}×${item.height}</b> tiles (${item.width*16}×${item.height*16} px)<br>
      NDS edits: <b>${item.diff_count}</b> tiles · Auto-flagged voids: <b>${item.exposed_void_count}</b><br>
      Scrolls: <b>${item.scrolls.length}</b> · BG3 override: <b>${item.bg3_override ? "Yes" : "No"}</b>
    `;
  } else {
    document.getElementById("insMeta").innerHTML = `
      Category: <b>${item.category}</b> · Size: <b>${item.width}×${item.height}</b> px<br>
      Has 256px: <b>${item.has_nds ? "Yes" : "No"}</b> · Has Orig: <b>${item.has_orig ? "Yes" : "No"}</b> · Has Borders: <b>${item.has_borders ? "Yes" : "No"}</b>
    `;
  }

  const a = getAuditEntry(MODE, item.id);
  document.querySelectorAll(".status-btn").forEach(b => {
    b.classList.toggle("active", b.dataset.st === (a.status || ""));
  });
  document.getElementById("insNotes").value = a.notes || "";
  renderPins();
}

function drawOverlay() {
  const item = FILTERED[CUR_IDX];
  const img = document.getElementById("roomImg");
  const cvs = document.getElementById("overlayCanvas");
  if (!item || !img.naturalWidth) return;

  const W = img.naturalWidth * ZOOM;
  const H = img.naturalHeight * ZOOM;
  cvs.width = W;
  cvs.height = H;
  const ctx = cvs.getContext("2d");
  ctx.clearRect(0, 0, W, H);

  if (SHOW_GRID) {
    const step = (MODE === "rooms" ? 16 : 8) * ZOOM;
    ctx.strokeStyle = "rgba(255,255,255,0.16)";
    ctx.lineWidth = 1;
    for (let x = 0; x <= W; x += step) { ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, H); ctx.stroke(); }
    for (let y = 0; y <= H; y += step) { ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(W, y); ctx.stroke(); }
  }

  if (SHOW_OVERLAY) {
    if (MODE === "rooms") {
      // Outer GBA safe interior (tiles 2..w-3, 2..h-3) vs NDS exposed ring (tiles 1..w-2, 1..h-2)
      const T = 16 * ZOOM;
      ctx.lineWidth = 2;
      ctx.strokeStyle = "rgba(88,166,255,0.85)";
      ctx.strokeRect(2 * T, 2 * T, (item.width - 4) * T, (item.height - 4) * T);
      ctx.strokeStyle = "rgba(210,153,34,0.85)";
      ctx.setLineDash([6, 4]);
      ctx.strokeRect(1 * T, 1 * T, (item.width - 2) * T, (item.height - 2) * T);

      // Scroll locks
      ctx.strokeStyle = "rgba(188,140,255,0.85)";
      ctx.setLineDash([4, 4]);
      for (const sc of item.scrolls) {
        ctx.strokeRect(sc.xStart * T, sc.yStart * T, (sc.xEnd - sc.xStart + 1) * T, (sc.yEnd - sc.yStart + 1) * T);
      }
      ctx.setLineDash([]);

      // Auto-flagged void hints
      if (item.sample_void_coords) {
        ctx.fillStyle = "rgba(248,81,73,0.32)";
        for (const [vx, vy] of item.sample_void_coords) {
          ctx.fillRect(vx * T, vy * T, T, T);
        }
      }
    } else if (!SHOW_GBA) {
      // Original 240x160 centered inside 256x192 (+8px L/R, +16px T/B)
      ctx.strokeStyle = "rgba(88,166,255,0.9)";
      ctx.lineWidth = 2;
      ctx.setLineDash([6, 4]);
      ctx.strokeRect(8 * ZOOM, 16 * ZOOM, (img.naturalWidth - 16) * ZOOM, (img.naturalHeight - 32) * ZOOM);
      ctx.setLineDash([]);
    }
  }

  if (SHOW_PINS) {
    const a = AUDIT[MODE][item.id];
    if (a && a.pins) {
      a.pins.forEach((p, i) => {
        const px = MODE === "rooms" ? (p.x + 0.5) * 16 * ZOOM : p.px * ZOOM;
        const py = MODE === "rooms" ? (p.y + 0.5) * 16 * ZOOM : p.py * ZOOM;
        if (MODE === "rooms") {
          ctx.strokeStyle = "#f85149";
          ctx.lineWidth = 2;
          ctx.strokeRect(p.x * 16 * ZOOM, p.y * 16 * ZOOM, 16 * ZOOM, 16 * ZOOM);
        }
        ctx.fillStyle = "#f85149";
        ctx.beginPath(); ctx.arc(px, py, 7, 0, Math.PI * 2); ctx.fill();
        ctx.fillStyle = "#fff";
        ctx.font = "bold 10px monospace";
        ctx.textAlign = "center"; ctx.textBaseline = "middle";
        ctx.fillText(String(i + 1), px, py);
      });
    }
  }
}

function renderPins() {
  const item = FILTERED[CUR_IDX];
  if (!item) return;
  const a = getAuditEntry(MODE, item.id);
  document.getElementById("pinCount").textContent = a.pins.length;
  const el = document.getElementById("pinList");
  el.innerHTML = a.pins.map((p, i) => {
    const label = MODE === "rooms"
      ? `#${i+1} (${p.x},${p.y}) BG1=${p.bg1 || "?"}${p.bg2 ? " BG2="+p.bg2 : ""}`
      : `#${i+1} px(${p.px},${p.py})`;
    return `<div class="pin-card">
      <div class="pin-head"><span>${label}</span><button class="pin-del" data-i="${i}">×</button></div>
      <input class="pin-note" data-i="${i}" value="${(p.note || "").replace(/"/g, "&quot;")}" placeholder="Pin note...">
    </div>`;
  }).join("");
  el.querySelectorAll(".pin-del").forEach(btn => {
    btn.onclick = () => {
      a.pins.splice(Number(btn.dataset.i), 1);
      persistAudit(); renderPins(); drawOverlay();
    };
  });
  el.querySelectorAll(".pin-note").forEach(inp => {
    inp.oninput = () => {
      a.pins[Number(inp.dataset.i)].note = inp.value;
      persistAudit();
    };
  });
}

document.getElementById("stage").addEventListener("mousemove", e => {
  const item = FILTERED[CUR_IDX];
  if (!item) return;
  const rect = document.getElementById("roomImg").getBoundingClientRect();
  const px = Math.floor((e.clientX - rect.left) / ZOOM);
  const py = Math.floor((e.clientY - rect.top) / ZOOM);
  if (MODE === "rooms") {
    const tx = Math.floor(px / 16), ty = Math.floor(py / 16);
    document.getElementById("hoverInfo").textContent = `Tile (${tx}, ${ty}) · px (${px}, ${py})`;
  } else {
    document.getElementById("hoverInfo").textContent = `px (${px}, ${py})`;
  }
});

document.getElementById("stage").addEventListener("click", async e => {
  const item = FILTERED[CUR_IDX];
  if (!item) return;
  const rect = document.getElementById("roomImg").getBoundingClientRect();
  const px = Math.floor((e.clientX - rect.left) / ZOOM);
  const py = Math.floor((e.clientY - rect.top) / ZOOM);
  const a = getAuditEntry(MODE, item.id);
  if (MODE === "rooms") {
    const tx = Math.max(0, Math.min(item.width - 1, Math.floor(px / 16)));
    const ty = Math.max(0, Math.min(item.height - 1, Math.floor(py / 16)));
    const res = await fetch(`/api/room_tile/${item.area}/${item.room_id}/${tx}/${ty}`);
    const info = await res.json();
    a.pins.push({ x: tx, y: ty, bg1: info.bg1, bg2: info.bg2, gba_bg1: info.gba_bg1, note: "" });
  } else {
    a.pins.push({ px, py, note: "" });
  }
  persistAudit(); renderPins(); drawOverlay();
});

document.querySelectorAll(".status-btn").forEach(btn => {
  btn.onclick = () => {
    const item = FILTERED[CUR_IDX];
    if (!item) return;
    getAuditEntry(MODE, item.id).status = btn.dataset.st;
    persistAudit(); renderSidebar(); renderCurrent();
  };
});

document.getElementById("insNotes").addEventListener("input", e => {
  const item = FILTERED[CUR_IDX];
  if (!item) return;
  getAuditEntry(MODE, item.id).notes = e.target.value;
  persistAudit();
});

document.getElementById("btnPrev").onclick = () => { if (CUR_IDX > 0) { CUR_IDX--; renderSidebar(); renderCurrent(); } };
document.getElementById("btnNext").onclick = () => { if (CUR_IDX < FILTERED.length - 1) { CUR_IDX++; renderSidebar(); renderCurrent(); } };
document.getElementById("btnReload").onclick = async () => {
  const curId = FILTERED[CUR_IDX] ? FILTERED[CUR_IDX].id : null;
  const res = await fetch("/api/state?t=" + Date.now());
  const data = await res.json();
  STATE = data.manifest;
  AUDIT = data.audit || { rooms: {}, cutscenes: {} };
  renderHeaderStats();
  renderBudgetTab();
  applyFilters();
  if (curId) {
    const idx = FILTERED.findIndex(x => x.id === curId);
    if (idx >= 0) { CUR_IDX = idx; renderSidebar(); renderCurrent(); }
  }
};
document.getElementById("btnBefore").onclick = () => {
  SHOW_GBA = !SHOW_GBA;
  document.getElementById("btnBefore").textContent = SHOW_GBA ? "Showing: GBA Orig (B)" : "Showing: NDS (B)";
  document.getElementById("btnBefore").classList.toggle("active", SHOW_GBA);
  renderCurrent();
};
document.getElementById("btnOverlay").onclick = () => {
  SHOW_OVERLAY = !SHOW_OVERLAY;
  document.getElementById("btnOverlay").classList.toggle("active", SHOW_OVERLAY);
  drawOverlay();
};
document.getElementById("btnGrid").onclick = () => {
  SHOW_GRID = !SHOW_GRID;
  document.getElementById("btnGrid").classList.toggle("active", SHOW_GRID);
  drawOverlay();
};
document.getElementById("btnPins").onclick = () => {
  SHOW_PINS = !SHOW_PINS;
  document.getElementById("btnPins").classList.toggle("active", SHOW_PINS);
  drawOverlay();
};
document.getElementById("selZoom").onchange = e => { ZOOM = Number(e.target.value); renderCurrent(); };
["fArea", "fTileset", "fStatus", "fSort", "fSearch"].forEach(id => {
  document.getElementById(id).addEventListener("input", applyFilters);
});

document.querySelectorAll(".tab").forEach(tab => {
  tab.onclick = () => {
    document.querySelectorAll(".tab").forEach(t => t.classList.remove("active"));
    tab.classList.add("active");
    const tname = tab.dataset.tab;
    if (tname === "budgets") {
      document.getElementById("mainRooms").style.display = "none";
      document.getElementById("mainBudgets").style.display = "flex";
    } else {
      MODE = tname;
      document.getElementById("mainBudgets").style.display = "none";
      document.getElementById("mainRooms").style.display = "flex";
      const fArea = document.getElementById("fArea");
      if (MODE === "rooms") {
        populateFilters();
        document.getElementById("fTileset").style.display = "";
        document.getElementById("fSort").style.display = "";
      } else {
        const cats = [...new Set(STATE.cutscenes.map(c => c.category))];
        fArea.innerHTML = '<option value="">All Categories</option>' + cats.map(c => `<option value="${c}">${c}</option>`).join("");
        document.getElementById("fTileset").style.display = "none";
        document.getElementById("fSort").style.display = "none";
      }
      CUR_IDX = 0;
      applyFilters();
    }
  };
});

document.addEventListener("keydown", e => {
  if (["INPUT", "TEXTAREA", "SELECT"].includes(document.activeElement.tagName)) return;
  if (e.key === "ArrowRight") document.getElementById("btnNext").click();
  else if (e.key === "ArrowLeft") document.getElementById("btnPrev").click();
  else if (e.key.toLowerCase() === "b") document.getElementById("btnBefore").click();
  else if (e.key.toLowerCase() === "o") document.getElementById("btnOverlay").click();
  else if (e.key.toLowerCase() === "g") document.getElementById("btnGrid").click();
  else if (e.key.toLowerCase() === "p") document.getElementById("btnPins").click();
  else if (e.key.toLowerCase() === "a") {
    const item = FILTERED[CUR_IDX];
    if (item) {
      getAuditEntry(MODE, item.id).status = "approved";
      persistAudit();
      if (CUR_IDX < FILTERED.length - 1) CUR_IDX++;
      renderSidebar(); renderCurrent();
    }
  }
});

function renderBudgetTab() {
  const rb = STATE.rom_budget;
  let html = "<h2>ROM Size Budget (8 MB = 8,388,608 bytes)</h2><table><tr><th>ROM</th><th>File Size</th><th>Used Bytes</th><th>Free Under 8MB (File)</th><th>Free Under 8MB (Used)</th><th>Status</th></tr>";
  for (const [name, info] of Object.entries(rb.roms)) {
    if (!info.exists) { html += `<tr><td>${name}</td><td colspan="5">Not built</td></tr>`; continue; }
    const st = info.over_8mb ? '<span class="badge b-bad">OVER 8MB</span>' : '<span class="badge b-ok">OK</span>';
    const sha = info.matches_baseline !== undefined ? (info.matches_baseline ? ' <span class="badge b-ok">GBA SHA-256 MATCH</span>' : ' <span class="badge b-bad">SHA MISMATCH</span>') : '';
    html += `<tr class="mono"><td>${name}</td><td>${info.file_size.toLocaleString()}</td><td>${info.used_bytes.toLocaleString()}</td><td>${info.free_under_8mb_file.toLocaleString()}</td><td>${info.free_under_8mb_used.toLocaleString()}</td><td>${st}${sha}</td></tr>`;
  }
  html += "</table><h2>Tileset VRAM & Metatile Headroom (Active Tilesets)</h2>";
  html += "<table><tr><th>TS</th><th>Rooms</th><th>8×8 Used</th><th>8×8 Free</th><th>Next Tile Idx</th><th>MT Used</th><th>MT Free</th><th>TileEnd</th><th>BGStart</th><th>Symbol</th></tr>";
  for (const t of STATE.tileset_budgets) {
    if (t.room_count === 0) continue;
    html += `<tr class="mono"><td>${t.tileset_id}</td><td>${t.room_count}</td><td>${t.tile_gfx_tiles}</td><td style="color:var(--ok)">${t.free_tiles_8x8}</td><td>0x${t.next_free_tile_idx.toString(16).toUpperCase()}</td><td>${t.used_metatiles}</td><td style="color:var(--ok)">${t.free_metatiles}</td><td>${t.tile_end_vram}</td><td>${t.bg_start_vram}</td><td>${t.tile_gfx_sym}</td></tr>`;
  }
  html += "</table>";
  document.getElementById("budgetView").innerHTML = html;
}

init();
</script>
</body>
</html>
"""


def run_server(port: int) -> None:
    loader = ab.AssetLoader()
    all_rooms = ab.parse_rooms()
    room_grid_cache: Dict[str, Tuple[int, int, List[int], Optional[List[int]], List[int]]] = {}

    def get_room_grids(area: str, rid: int):
        key = f"{area}_{rid}"
        if key not in room_grid_cache:
            r = all_rooms[area][rid]
            bg1_nds_raw, _ = loader.load_bytes(r["pBg1Data"], nds=True)
            w, h, bg1_nds = rle_decompress(bg1_nds_raw)
            bg1_gba_raw, _ = loader.load_bytes(r["pBg1Data"], nds=False)
            _, _, bg1_gba = rle_decompress(bg1_gba_raw)
            bg2_nds = None
            if r.get("bg2Prop") in ("BG_PROP_RLE_COMPRESSED", "BG_PROP_MOVING") and r.get("pBg2Data") in loader.syms:
                bg2_raw, _ = loader.load_bytes(r["pBg2Data"], nds=True)
                _, _, bg2_nds = rle_decompress(bg2_raw)
            room_grid_cache[key] = (w, h, bg1_nds, bg2_nds, bg1_gba)
        return room_grid_cache[key]

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            pass

        def _send(self, code: int, body: bytes, ctype: str):
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            path = urllib.parse.urlparse(self.path).path
            if path == "/" or path == "/index.html":
                self._send(200, GALLERY_HTML.encode("utf-8"), "text/html; charset=utf-8")
                return
            if path == "/api/state":
                manifest = json.loads((CACHE_DIR / "manifest.json").read_text())
                audit = load_audit_state()
                payload = json.dumps({"manifest": manifest, "audit": audit}).encode("utf-8")
                self._send(200, payload, "application/json")
                return
            m_tile = re.match(r"^/api/room_tile/(\w+)/(\d+)/(\d+)/(\d+)$", path)
            if m_tile:
                area, rid, tx, ty = m_tile.group(1), int(m_tile.group(2)), int(m_tile.group(3)), int(m_tile.group(4))
                w, h, bg1_nds, bg2_nds, bg1_gba = get_room_grids(area, rid)
                idx = ty * w + tx
                info = {
                    "bg1": f"0x{bg1_nds[idx]:04X}" if 0 <= idx < len(bg1_nds) else None,
                    "bg2": f"0x{bg2_nds[idx]:04X}" if (bg2_nds and 0 <= idx < len(bg2_nds) and bg2_nds[idx]) else None,
                    "gba_bg1": f"0x{bg1_gba[idx]:04X}" if 0 <= idx < len(bg1_gba) else None,
                }
                self._send(200, json.dumps(info).encode("utf-8"), "application/json")
                return
            if path.startswith("/img/rooms/"):
                fp = (CACHE_DIR / "rooms" / Path(path).name).resolve()
                if fp.exists() and str(fp).startswith(str((CACHE_DIR / "rooms").resolve())):
                    self._send(200, fp.read_bytes(), "image/png")
                    return
            if path.startswith("/img/cutscenes/"):
                rel = urllib.parse.unquote(path[len("/img/cutscenes/"):])
                fp = (VIEWPORT_ASSETS_DIR / rel).resolve()
                if fp.exists() and str(fp).startswith(str(VIEWPORT_ASSETS_DIR.resolve())):
                    ctype = mimetypes.guess_type(str(fp))[0] or "image/png"
                    self._send(200, fp.read_bytes(), ctype)
                    return
            self._send(404, b"Not found", "text/plain")

        def do_POST(self):
            path = urllib.parse.urlparse(self.path).path
            if path == "/api/audit":
                n = int(self.headers.get("Content-Length", "0"))
                body = self.rfile.read(n)
                data = json.loads(body.decode("utf-8"))
                save_audit_state(data)
                self._send(200, b'{"ok":true}', "application/json")
                return
            self._send(404, b"Not found", "text/plain")

    class ReusableTCPServer(socketserver.TCPServer):
        allow_reuse_address = True

    with ReusableTCPServer(("127.0.0.1", port), Handler) as httpd:
        print(f"Review gallery running at http://127.0.0.1:{port}/  (Ctrl+C to stop)")
        print(f"Audit marks save automatically to: {AUDIT_JSON}")
        try:
            httpd.serve_forever()
        except KeyboardInterrupt:
            print("\nStopped.")


def main():
    ap = argparse.ArgumentParser(description="MZM NDS 256x192 offline renderer & review gallery.")
    ap.add_argument("--render-only", action="store_true", help="Render rooms and print triage summary, then exit")
    ap.add_argument("--serve", action="store_true", help="Launch local HTTP review gallery")
    ap.add_argument("--no-render", action="store_true", help="Skip rendering and serve existing cache")
    ap.add_argument("--force", action="store_true", help="Force re-render even if PNG already cached")
    ap.add_argument("--area", type=str, default=None, help="Only render rooms in this area")
    ap.add_argument("--room", type=str, default=None, help="Only render a single room (e.g. brinstar_0)")
    ap.add_argument("--port", type=int, default=8765, help="HTTP server port (default 8765)")
    args = ap.parse_args()

    if not args.no_render:
        manifest = build_cache(area_filter=args.area, room_filter=args.room, force=args.force)
        rooms = manifest["rooms"]
        flagged = sorted([r for r in rooms if r["exposed_void_count"] > 0], key=lambda x: -x["exposed_void_count"])
        print(f"Total rooms in gallery: {len(rooms)} | Rooms with auto-flagged void border tiles: {len(flagged)}")
        if flagged:
            print("Top 15 auto-flagged rooms:")
            for r in flagged[:15]:
                print(
                    f"  {r['id']:14s}  TS={r['tileset']:2d}  size={r['width']:2d}x{r['height']:2d}  "
                    f"void_border={r['exposed_void_count']:3d}  nds_edits={r['diff_count']:3d}"
                )

    if args.serve and not args.render_only:
        run_server(args.port)


if __name__ == "__main__":
    main()
