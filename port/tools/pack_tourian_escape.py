#!/usr/bin/env python3
"""
Pack all expanded 256x192 / 288x192 / 256x352 Tourian Escape NDS assets from
port/assets/viewport_256x192/escapes/ into port/include/extracted/data/tourian_escape/.
"""

import os
import re
import struct
import sys
import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, ROOT)
from port.tools.pack_menu_pngs import (
    decompress_lz77,
    compress_lz77,
    write_u32_inc,
    tile_to_4bpp,
    cluster_tiles,
)
from port.tools.export_expansion_canvases import load_pal

DATA_DIR = os.path.join(ROOT, "data/tourian_escape")
INC_DIR = os.path.join(ROOT, "port/include/extracted/data/tourian_escape")
ESC_DIR = os.path.join(ROOT, "port/assets/viewport_256x192/escapes")
os.makedirs(INC_DIR, exist_ok=True)


def resolve_border_or_canvas(png_file):
    border_name = re.sub(r"_\d+x\d+\.png$", "_borders.png", png_file)
    bpath = os.path.join(ESC_DIR, border_name)
    if os.path.exists(bpath):
        return bpath
    return os.path.join(ESC_DIR, png_file)


def render_orig_4bpp_rgb(orig_gfx, orig_tt, pal256, w_tiles, h_tiles, ci0_rgb=None):
    out = np.zeros((h_tiles * 8, w_tiles * 8, 3), dtype=np.uint8)
    bg0 = ci0_rgb if ci0_rgb is not None else pal256[0]
    for ty in range(h_tiles):
        for tx in range(w_tiles):
            e = orig_tt[ty * 32 + tx]
            tid = e & 0x3FF
            hf = bool(e & 0x400)
            vf = bool(e & 0x800)
            bank = (e >> 12) & 0xF
            tb = orig_gfx[tid * 32 : (tid + 1) * 32]
            for py in range(8):
                sy_i = (7 - py) if vf else py
                row_off = sy_i * 4
                for px in range(8):
                    sx_i = (7 - px) if hf else px
                    b = tb[row_off + (sx_i >> 1)]
                    ci = (b >> 4) & 0xF if (sx_i & 1) else (b & 0xF)
                    out[ty * 8 + py, tx * 8 + px] = bg0 if ci == 0 else pal256[bank * 16 + ci]
    return out


def quantize_tile(tile_f, allowed_banks, bank_pals, pal256, ci0_rgb=None):
    best_b, best_err, best_idx = allowed_banks[0], 1e18, None
    for b in allowed_banks:
        bp = bank_pals[b]
        diff = tile_f[:, None, :] - bp[None, :, :]
        dists = 2.0 * diff[:, :, 0] ** 2 + 4.0 * diff[:, :, 1] ** 2 + 3.0 * diff[:, :, 2] ** 2
        idx_a = np.argmin(dists, axis=1)
        err = float(np.sum(dists[np.arange(64), idx_a]))
        if err < best_err:
            best_err = err
            best_b = b
            best_idx = idx_a
    indices = [int(i) for i in best_idx]
    if ci0_rgb is not None:
        qrgb = [ci0_rgb if i == 0 else pal256[best_b * 16 + i] for i in indices]
    else:
        qrgb = [pal256[best_b * 16 + i] for i in indices]
    return best_b, indices, qrgb


def make_bank_pals(pal256, allowed_banks, ci0_rgb=None, opaque=False):
    out = {}
    for b in allowed_banks:
        if ci0_rgb is not None:
            out[b] = np.array([ci0_rgb] + [pal256[b * 16 + i] for i in range(1, 16)], dtype=np.float32)
        elif opaque:
            # Avoid index 0 (transparent) by giving it a huge distance
            out[b] = np.array([(-1000.0, -1000.0, -1000.0)] + [pal256[b * 16 + i] for i in range(1, 16)], dtype=np.float32)
        else:
            out[b] = np.array([pal256[0]] + [pal256[b * 16 + i] for i in range(1, 16)], dtype=np.float32)
    return out


def pack_single_bg(
    name,
    png_file,
    gfx_name,
    tt_name,
    pal_name,
    allowed_banks,
    orig_w,
    orig_h,
    pad_l,
    pad_t,
    max_cb_tiles,
    size_512x256=False,
    chroma_key=False,
    opaque=False,
    extra_repack_tiles=None,
):
    extra_repack = set(extra_repack_tiles or [])
    orig_gfx = decompress_lz77(open(f"{DATA_DIR}/{gfx_name}", "rb").read())
    orig_tt = list(struct.unpack("<1024H", decompress_lz77(open(f"{DATA_DIR}/{tt_name}", "rb").read())))
    pal256 = [c[:3] for c in load_pal(f"tourian_escape/{pal_name}", 0)]

    new_gfx = bytearray(b"\x00" * 32)  # tile 0 = transparent/black
    bytes_to_tid = {b"\x00" * 32: 0}

    def remap(e):
        tid = e & 0x3FF
        tb = orig_gfx[tid * 32 : (tid + 1) * 32]
        if tb not in bytes_to_tid:
            nt = len(new_gfx) // 32
            new_gfx.extend(tb)
            bytes_to_tid[tb] = nt
        return (e & 0xFC00) | bytes_to_tid[tb]

    n_tt = 2048 if size_512x256 else 1024
    new_tt = [0] * n_tt

    def sb_idx(tx, ty):
        if size_512x256:
            return (tx // 32) * 1024 + ty * 32 + (tx % 32)
        return ty * 32 + tx

    for ty in range(orig_h):
        for tx in range(orig_w):
            new_tt[sb_idx(tx, ty)] = remap(orig_tt[ty * 32 + tx])

    ci0_rgb = (0, 248, 0) if chroma_key else None
    rgba = np.array(Image.open(resolve_border_or_canvas(png_file)).convert("RGBA"), dtype=np.uint8)
    tw, th = rgba.shape[1] // 8, rgba.shape[0] // 8
    rgb = rgba[:, :, :3].copy()
    if extra_repack:
        orig_rgb = render_orig_4bpp_rgb(orig_gfx, orig_tt, pal256, orig_w, orig_h, ci0_rgb=ci0_rgb)
        sub_rgba = rgba[pad_t * 8 : (pad_t + orig_h) * 8, pad_l * 8 : (pad_l + orig_w) * 8]
        sub_rgb = rgb[pad_t * 8 : (pad_t + orig_h) * 8, pad_l * 8 : (pad_l + orig_w) * 8]
        transparent_mask = sub_rgba[:, :, 3] == 0
        sub_rgb[transparent_mask] = orig_rgb[transparent_mask]
    arr = rgb.astype(np.float32)
    bank_pals = make_bank_pals(pal256, allowed_banks, ci0_rgb=ci0_rgb, opaque=opaque)

    records = []
    mod_x = 64 if size_512x256 else 32
    for sy in range(th):
        for sx in range(tw):
            if pad_l <= sx < pad_l + orig_w and pad_t <= sy < pad_t + orig_h and (sx, sy) not in extra_repack:
                continue
            tm_x = (sx - pad_l) % mod_x
            tm_y = (sy - pad_t) % 32
            tile_f = arr[sy * 8 : (sy + 1) * 8, sx * 8 : (sx + 1) * 8].reshape(64, 3)
            b, indices, qrgb = quantize_tile(tile_f, allowed_banks, bank_pals, pal256, ci0_rgb)
            if all(i == 0 for i in indices):
                new_tt[sb_idx(tm_x, tm_y)] = 0
                continue
            records.append(((tm_x, tm_y), b, indices, qrgb))

    free_slots = list(range(len(new_gfx) // 32, max_cb_tiles))
    unique, mapping = cluster_tiles(records, len(free_slots))
    for ui, (_, indices, _) in enumerate(unique):
        new_gfx.extend(tile_to_4bpp(indices))
    for (tm_x, tm_y), (ui, fb) in mapping.items():
        bank = unique[ui][0]
        new_tt[sb_idx(tm_x, tm_y)] = (bank << 12) | fb | free_slots[ui]

    assert len(new_gfx) // 32 <= max_cb_tiles, f"{name}: {len(new_gfx)//32} > {max_cb_tiles}"
    gfx_comp = compress_lz77(bytes(new_gfx))
    assert decompress_lz77(gfx_comp) == bytes(new_gfx)
    n_gfx = write_u32_inc(f"{INC_DIR}/{gfx_name}.inc", gfx_comp)

    tt_bytes = struct.pack(f"<{n_tt}H", *new_tt)
    tt_comp = compress_lz77(tt_bytes)
    assert decompress_lz77(tt_comp) == tt_bytes
    n_tt_u32 = write_u32_inc(f"{INC_DIR}/{tt_name}.inc", tt_comp)
    print(f"  {name:42s}: {len(new_gfx)//32:4d}/{max_cb_tiles:4d} tiles ({len(records):3d} margin -> {len(unique):3d}), gfx={n_gfx} u32s, tt={n_tt_u32} u32s")


def pack_samus_looking():
    """Pack SS6 samus_samus_in_her_ship_looking (256x192), preserving OBJ tiles 0x300..0x3FF!"""
    orig_gfx = decompress_lz77(open(f"{DATA_DIR}/samus_samus_in_her_ship_looking.gfx.lz", "rb").read())
    orig_l = list(struct.unpack("<1024H", decompress_lz77(open(f"{DATA_DIR}/samus_samus_in_her_ship_looking_left.tt", "rb").read())))
    orig_r = list(struct.unpack("<1024H", decompress_lz77(open(f"{DATA_DIR}/samus_samus_in_her_ship_looking_right.tt", "rb").read())))
    pal256 = [c[:3] for c in load_pal("tourian_escape/samus_looking_around.pal", 0)]
    allowed_banks = [0, 1, 2, 3, 4, 5]

    new_gfx = bytearray(b"\x00" * 32)
    bytes_to_tid = {b"\x00" * 32: 0}

    def remap(e):
        tid = e & 0x3FF
        tb = orig_gfx[tid * 32 : (tid + 1) * 32]
        if tb not in bytes_to_tid:
            nt = len(new_gfx) // 32
            new_gfx.extend(tb)
            bytes_to_tid[tb] = nt
        return (e & 0xFC00) | bytes_to_tid[tb]

    new_l = [0] * 1024
    new_r = [0] * 1024
    for ty in range(20):
        for tx in range(30):
            new_l[ty * 32 + tx] = remap(orig_l[ty * 32 + tx])
            new_r[ty * 32 + tx] = remap(orig_r[ty * 32 + tx])

    max_bg_tiles = 768  # 0x300..0x3FF reserved for OAM darkening bar!
    img = Image.open(resolve_border_or_canvas("tourian_escape_samus_looking_256x192.png")).convert("RGB")
    arr = np.array(img, dtype=np.float32)
    bank_pals = make_bank_pals(pal256, allowed_banks, opaque=True)

    records = []
    for sy in range(24):
        for sx in range(32):
            if 1 <= sx < 31 and 2 <= sy < 22:
                continue
            tm_x = (sx - 1) % 32
            tm_y = (sy - 2) % 32
            tile_f = arr[sy * 8 : (sy + 1) * 8, sx * 8 : (sx + 1) * 8].reshape(64, 3)
            b, indices, qrgb = quantize_tile(tile_f, allowed_banks, bank_pals, pal256)
            records.append(((tm_x, tm_y), b, indices, qrgb))

    free_slots = list(range(len(new_gfx) // 32, max_bg_tiles))
    unique, mapping = cluster_tiles(records, len(free_slots))
    for ui, (_, indices, _) in enumerate(unique):
        new_gfx.extend(tile_to_4bpp(indices))
    for (tm_x, tm_y), (ui, fb) in mapping.items():
        bank = unique[ui][0]
        entry = (bank << 12) | fb | free_slots[ui]
        new_l[tm_y * 32 + tm_x] = entry
        new_r[tm_y * 32 + tm_x] = entry

    assert len(new_gfx) // 32 <= max_bg_tiles
    # Pad to 0x300 (768 tiles) and copy original tiles 0x300..0x3FF verbatim for OAM darkening bars!
    if len(new_gfx) < 768 * 32:
        new_gfx.extend(b"\x00" * (768 * 32 - len(new_gfx)))
    new_gfx.extend(orig_gfx[768 * 32 : 1024 * 32])
    assert len(new_gfx) == 1024 * 32

    gfx_comp = compress_lz77(bytes(new_gfx))
    assert decompress_lz77(gfx_comp) == bytes(new_gfx)
    n_gfx = write_u32_inc(f"{INC_DIR}/samus_samus_in_her_ship_looking.gfx.lz.inc", gfx_comp)
    for fn, tt in [("samus_samus_in_her_ship_looking_left.tt", new_l), ("samus_samus_in_her_ship_looking_right.tt", new_r)]:
        tb = struct.pack("<1024H", *tt)
        tc = compress_lz77(tb)
        assert decompress_lz77(tc) == tb
        write_u32_inc(f"{INC_DIR}/{fn}.inc", tc)
    print(f"  {'samus_looking (L+R + OAM 0x300)':42s}: {len(free_slots) - (max_bg_tiles - len(unique) - (max_bg_tiles - len(free_slots))):4d} -> {768 - (len(free_slots)-len(unique)):4d}/768 BG tiles, gfx={n_gfx} u32s")


def pack_samus_looking_at_sky():
    """Pack SS11/12 BG0 (256x512, <=640 tiles), BG1+BG2 (256x512 each, <=1024 shared tiles)."""
    pal256 = [c[:3] for c in load_pal("tourian_escape/samus_looking_at_sky.pal", 0)]

    # --- 1. BG0: samus_looking_at_sky_sky_background (256x512, max 640 tiles so SB26..31 are free!) ---
    orig_sbg = decompress_lz77(open(f"{DATA_DIR}/samus_looking_at_sky_sky_background.gfx.lz", "rb").read())
    orig_stt = list(struct.unpack("<1024H", decompress_lz77(open(f"{DATA_DIR}/samus_looking_at_sky_sky_background.tt", "rb").read())))
    sky_rgba = np.array(Image.open(resolve_border_or_canvas("tourian_escape_sky_bg_256x352.png")).convert("RGBA"), dtype=np.uint8)
    sky_rgb = sky_rgba[:, :, :3].copy()
    orig_sky_rgb = render_orig_4bpp_rgb(orig_sbg, orig_stt, pal256, 30, 32)
    sky_center_mask = sky_rgba[16:272, 8:248, 3] == 0
    sky_rgb[16:272, 8:248][sky_center_mask] = orig_sky_rgb[sky_center_mask]
    arr_sky = sky_rgb.astype(np.float32)
    allowed_sky = [6, 7, 8]
    bp_sky = make_bank_pals(pal256, allowed_sky, opaque=True)

    # Quantize all 32x44 tiles and cluster to <= 640 tiles (preserves fidelity while fitting 0x8000..0xCFFF!)
    records = []
    for sy in range(44):
        tm_y = (sy - 2) % 64
        for sx in range(32):
            tm_x = (sx - 1) % 32
            tile_f = arr_sky[sy * 8 : (sy + 1) * 8, sx * 8 : (sx + 1) * 8].reshape(64, 3)
            b, indices, qrgb = quantize_tile(tile_f, allowed_sky, bp_sky, pal256)
            records.append(((tm_x, tm_y), b, indices, qrgb))
    unique, mapping = cluster_tiles(records, 639)  # reserve tile 0
    sbg_gfx = bytearray(b"\x00" * 32)
    for _, indices, _ in unique:
        sbg_gfx.extend(tile_to_4bpp(indices))
    sbg_tt = [0] * 2048
    for (tm_x, tm_y), (ui, fb) in mapping.items():
        bank = unique[ui][0]
        sbg_tt[tm_y * 32 + tm_x] = (bank << 12) | fb | (ui + 1)
    # Fill remaining offscreen rows 42..61 with row 41 (dark red-black) just in case
    for r in range(42, 62):
        sbg_tt[r * 32 : (r + 1) * 32] = sbg_tt[41 * 32 : 42 * 32]
    assert len(sbg_gfx) // 32 <= 640
    c_gfx = compress_lz77(bytes(sbg_gfx))
    c_tt = compress_lz77(struct.pack("<2048H", *sbg_tt))
    n_g = write_u32_inc(f"{INC_DIR}/samus_looking_at_sky_sky_background.gfx.lz.inc", c_gfx)
    n_t = write_u32_inc(f"{INC_DIR}/samus_looking_at_sky_sky_background.tt.inc", c_tt)
    print(f"  {'sky_background (256x512)':42s}: {len(sbg_gfx)//32:4d}/ 640 tiles, gfx={n_g} u32s, tt={n_t} u32s")

    # --- 2. BG1 (top) + BG2 (bottom) sharing samus_looking_at_sky.gfx.lz (<=1024 tiles) ---
    orig_fg = decompress_lz77(open(f"{DATA_DIR}/samus_looking_at_sky.gfx.lz", "rb").read())
    orig_top = list(struct.unpack("<1024H", decompress_lz77(open(f"{DATA_DIR}/samus_looking_at_sky_top.tt", "rb").read())))
    orig_bot = list(struct.unpack("<1024H", decompress_lz77(open(f"{DATA_DIR}/samus_looking_at_sky_bottom.tt", "rb").read())))

    fg_gfx = bytearray(b"\x00" * 32)
    b2t = {b"\x00" * 32: 0}

    def remap_fg(e):
        tid = e & 0x3FF
        tb = orig_fg[tid * 32 : (tid + 1) * 32]
        if tb not in b2t:
            nt = len(fg_gfx) // 32
            fg_gfx.extend(tb)
            b2t[tb] = nt
        return (e & 0xFC00) | b2t[tb]

    new_top = [0] * 2048  # 32x64
    new_bot = [0] * 2048  # 32x64
    for r in range(32):
        for c in range(30):
            new_top[r * 32 + c] = remap_fg(orig_top[r * 32 + c])
    for r in range(8):
        for c in range(30):
            new_bot[r * 32 + c] = remap_fg(orig_bot[r * 32 + c])

    img_fg = Image.open(resolve_border_or_canvas("tourian_escape_sky_fg_256x352.png")).convert("RGB")
    arr_fg = np.array(img_fg, dtype=np.float32)
    allowed_fg = [0, 1, 2, 3, 4, 5]
    ci0_rgb = (0, 248, 0)
    bp_fg = make_bank_pals(pal256, allowed_fg, ci0_rgb=ci0_rgb)

    records = []
    # Top part: sy=0..33 -> new_top rows (sy-2)%64 (only margin cols sx=0,31 and top sy=0..1)
    for sy in range(34):
        tm_y = (sy - 2) % 64
        for sx in range(32):
            if 1 <= sx < 31 and 2 <= sy < 34:
                continue
            tm_x = (sx - 1) % 32
            tile_f = arr_fg[sy * 8 : (sy + 1) * 8, sx * 8 : (sx + 1) * 8].reshape(64, 3)
            b, indices, qrgb = quantize_tile(tile_f, allowed_fg, bp_fg, pal256, ci0_rgb)
            if all(i == 0 for i in indices):
                continue
            records.append((("top", tm_x, tm_y), b, indices, qrgb))
    # Bottom part: sy=34..43 -> new_bot rows 0..9 (margin cols sx=0,31 for sy=34..41, and all cols for sy=42..43)
    for sy in range(34, 44):
        tm_y = sy - 34
        for sx in range(32):
            if 1 <= sx < 31 and sy < 42:
                continue
            tm_x = (sx - 1) % 32
            tile_f = arr_fg[sy * 8 : (sy + 1) * 8, sx * 8 : (sx + 1) * 8].reshape(64, 3)
            b, indices, qrgb = quantize_tile(tile_f, allowed_fg, bp_fg, pal256, ci0_rgb)
            if all(i == 0 for i in indices):
                continue
            records.append((("bot", tm_x, tm_y), b, indices, qrgb))

    free_slots = list(range(len(fg_gfx) // 32, 1024))
    unique, mapping = cluster_tiles(records, len(free_slots))
    for _, indices, _ in unique:
        fg_gfx.extend(tile_to_4bpp(indices))
    for (which, tm_x, tm_y), (ui, fb) in mapping.items():
        bank = unique[ui][0]
        entry = (bank << 12) | fb | free_slots[ui]
        if which == "top":
            new_top[tm_y * 32 + tm_x] = entry
        else:
            new_bot[tm_y * 32 + tm_x] = entry

    assert len(fg_gfx) // 32 <= 1024
    c_fg = compress_lz77(bytes(fg_gfx))
    c_top = compress_lz77(struct.pack("<2048H", *new_top))
    c_bot = compress_lz77(struct.pack("<2048H", *new_bot))
    n_fg = write_u32_inc(f"{INC_DIR}/samus_looking_at_sky.gfx.lz.inc", c_fg)
    n_top = write_u32_inc(f"{INC_DIR}/samus_looking_at_sky_top.tt.inc", c_top)
    n_bot = write_u32_inc(f"{INC_DIR}/samus_looking_at_sky_bottom.tt.inc", c_bot)
    print(f"  {'sky_fg (top+bot 256x512)':42s}: {len(fg_gfx)//32:4d}/1024 tiles ({len(records):3d} margin -> {len(unique):3d}), gfx={n_fg} u32s")


def pack_ship_going_to_crash_fireball():
    """Extend SS9 ship_going_to_crash.gfx.lz OBJ VRAM (640 -> 896 tiles) with top/bottom/right fireball strips."""
    orig_gfx = bytearray(decompress_lz77(open(f"{DATA_DIR}/ship_going_to_crash.gfx.lz", "rb").read()))
    assert len(orig_gfx) == 640 * 32  # 20 rows of 32 tiles (0x000..0x27F)
    pal256 = [c[:3] for c in load_pal("tourian_escape/samus_going_to_crash.pal", 0)]
    # Fireball uses palette bank 5
    bank5 = np.array([pal256[5 * 16 + i] for i in range(16)], dtype=np.float32)

    img = Image.open(resolve_border_or_canvas("tourian_escape_fireball_256x192.png")).convert("RGBA")
    arr = np.array(img, dtype=np.float32)

    # Expand OBJ VRAM to 28 rows * 32 tiles = 896 tiles (0x000..0x37F)
    new_gfx = bytearray(896 * 32)
    new_gfx[: len(orig_gfx)] = orig_gfx

    def encode_rgba_tile(px_rgba):
        idxs = []
        for y in range(8):
            for x in range(8):
                r, g, b, a = px_rgba[y, x]
                if a < 128:
                    idxs.append(0)
                else:
                    # Match against bank 5 colors 1..15
                    diff = bank5[1:] - np.array([r, g, b], dtype=np.float32)
                    dists = 2.0 * diff[:, 0] ** 2 + 4.0 * diff[:, 1] ** 2 + 3.0 * diff[:, 2] ** 2
                    idxs.append(int(np.argmin(dists)) + 1)
        return tile_to_4bpp(idxs)

    def put_tile(tid, x0, y0):
        tb = encode_rgba_tile(arr[y0 : y0 + 8, x0 : x0 + 8])
        new_gfx[tid * 32 : (tid + 1) * 32] = tb

    # Top strip: y=0..15, x=96..255 -> 5x (32x16) at rows 20..21 (0x280, 0x284, 0x288, 0x28C, 0x290)
    for si in range(5):
        base = 0x280 + si * 4
        for ty in range(2):
            for tx in range(4):
                put_tile(base + ty * 32 + tx, 96 + si * 32 + tx * 8, ty * 8)

    # Bottom strip: y=176..191, x=96..255 -> 5x (32x16) at rows 22..23 (0x2C0, 0x2C4, 0x2C8, 0x2CC, 0x2D0)
    for si in range(5):
        base = 0x2C0 + si * 4
        for ty in range(2):
            for tx in range(4):
                put_tile(base + ty * 32 + tx, 96 + si * 32 + tx * 8, 176 + ty * 8)

    # Right strip: y=16..175, x=248..255 -> 5x (8x32) at rows 24..27 (0x300, 0x301, 0x302, 0x303, 0x304)
    for si in range(5):
        base = 0x300 + si
        for ty in range(4):
            put_tile(base + ty * 32, 248, 16 + si * 32 + ty * 8)

    c_gfx = compress_lz77(bytes(new_gfx))
    assert decompress_lz77(c_gfx) == bytes(new_gfx)
    n_g = write_u32_inc(f"{INC_DIR}/ship_going_to_crash.gfx.lz.inc", c_gfx)
    print(f"  {'ship_going_to_crash fireball OBJ':42s}:  896/1024 tiles, gfx={n_g} u32s")


def main():
    print("=== Packing ALL Tourian Escape NDS assets ===")
    # SS2, SS3, SS9: zebes (288x192, 512x256, max 1024 tiles)
    pack_single_bg(
        "zebes (288x192, 512x256)",
        "tourian_escape_zebes_288x192.png",
        "zebes.gfx.lz", "zebes.tt", "exploding.pal",
        [0, 1, 2, 3, 4], 30, 20, 1, 2, 1024, size_512x256=True, opaque=True,
    )
    # SS6: samus_looking (256x192, preserves 0x300..0x3FF)
    pack_samus_looking()
    # SS7: samus_surrounded_background (256x192, max 896 tiles!)
    pack_single_bg(
        "samus_surrounded_bg (256x192, <=896)",
        "tourian_escape_samus_surrounded_256x192.png",
        "samus_surrounded_background.gfx.lz", "samus_surrounded_background.tt", "samus_surrounded.pal",
        [0, 1, 2, 3, 4], 30, 20, 1, 2, 896, opaque=False,
    )
    # SS8: samus_getting_shot (256x192, max 896 tiles!)
    pack_single_bg(
        "samus_getting_shot (256x192, <=896)",
        "tourian_escape_samus_getting_shot_256x192.png",
        "samus_getting_shot.gfx.lz", "samus_getting_shot.tt", "samus_getting_shot.pal",
        [0, 1, 2], 30, 20, 1, 2, 896, opaque=True,
    )
    # SS9: fireball OBJ
    pack_ship_going_to_crash_fireball()
    # SS10: ship_crashing_foreground & explosion (256x192, max 896 tiles!)
    pack_single_bg(
        "ship_crashing_foreground (256x192)",
        "tourian_escape_crash_fg_256x192.png",
        "ship_crashing_foreground.gfx.lz", "ship_crashing_foreground.tt", "samus_crashing_foreground.pal",
        [0, 1, 2], 30, 20, 1, 2, 896, chroma_key=True,
    )
    pack_single_bg(
        "ship_crashing_explosion (256x192)",
        "tourian_escape_crash_exp_256x192.png",
        "ship_crashing_explosion.gfx.lz", "ship_crashing_explosion.tt", "479f80.pal",
        [0, 6], 30, 20, 1, 2, 896, opaque=False,
        extra_repack_tiles=[(1, sy) for sy in range(11, 22)] + [(sx, 21) for sx in range(15, 24)],
    )
    # SS11/12: samus_looking_at_sky (BG0/BG1/BG2 all 256x512!)
    pack_samus_looking_at_sky()
    # SS13: samus_looking_at_mother_ship BG0 & BG1 (both 288x192, 512x256, max 896 tiles!)
    pack_single_bg(
        "mothership_fg BG0 (288x192, 512x256)",
        "tourian_escape_mothership_fg_288x192.png",
        "samus_looking_at_mother_ship.gfx.lz", "samus_looking_at_mother_ship.tt", "samus_looking_at_mother_ship.pal",
        [0, 1, 2, 3, 4], 30, 20, 2, 2, 896, size_512x256=True, chroma_key=True,
    )
    pack_single_bg(
        "mothership_bg BG1 (288x192, 512x256)",
        "tourian_escape_mothership_bg_288x192.png",
        "samus_looking_at_mother_ship_mother_ship.gfx.lz", "samus_looking_at_mother_ship_mother_ship.tt", "samus_looking_at_mother_ship.pal",
        [0, 5, 6, 7, 8, 9], 30, 20, 2, 2, 896, size_512x256=True, opaque=True,
    )


if __name__ == "__main__":
    main()
