#!/usr/bin/env python3
"""
Pack ALL 26 expanded in-game cutscene PNGs from port/assets/viewport_256x192/cutscenes/
into include/extracted/data/cutscenes/.

Reads authoritative gfx/tt/pal/banks/padding from expansion_audit.json and applies
per-cutscene VRAM charblock ceilings, transparency flags, and secondary tiletable protection/mirroring.
"""

import json
import os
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

AUDIT_JSON = os.path.join(ROOT, "port/assets/viewport_256x192/expansion_audit.json")
PNG_DIR = os.path.join(ROOT, "port/assets/viewport_256x192/cutscenes")
DATA_DIR = os.path.join(ROOT, "data")
INC_DIR = os.path.join(ROOT, "port/include/extracted/data")


# Per-cutscene overrides for VRAM charblock ceilings, foreground transparency,
# protected secondary tiletables, and full-frame animation tiletables to mirror margins into.
OVERRIDES = {
    "mecha_sees_samus_256x192.png": dict(max_cb_tiles=960),
    "enter_tourian_bg_256x192.png": dict(
        orig_w_tiles=31,
        pad_l_tiles=1,
        extra_margin_tiles=[(0, 0)],
    ),
    "enter_tourian_fg_256x192.png": dict(max_cb_tiles=768, use_pal0_as_transparent=True),
    "ridley_spawn_bg_256x192.png": dict(max_cb_tiles=832),
    "ridley_in_space_ridley_suspicious_256x192.png": dict(
        max_cb_tiles=832, use_pal0_as_transparent=True,
        mirror_margin_tts=["ridley_suspicious_squinted_eyes.tt"],
    ),
    "ridley_in_space_ridley_sitting_256x352.png": dict(
        max_cb_tiles=768, use_pal0_as_transparent=True,
    ),
    "ridley_spawn_samus_helmet_256x192.png": dict(
        max_cb_tiles=1024, use_pal0_as_transparent=True, protect_tts=["samus_face.tt"],
    ),
    "kraid_rising_close_up_256x192.png": dict(
        max_cb_tiles=1024,
        mirror_margin_tts=[
            "kraid_close_up_eyes_closed.tt",
            "kraid_close_up_eyes_barely_opened.tt",
            "kraid_close_up_eyes_a_little_opened.tt",
        ],
    ),
    "kraid_rising_cave_bg_256x192.png": dict(max_cb_tiles=768),
    "mother_brain_eye_bg_256x192.png": dict(
        max_cb_tiles=1024, protect_tts=["glass.tt"],
    ),
    "getting_fully_powered_suit_bg_256x352.png": dict(max_cb_tiles=768, gfx_as_u8=True),
    "before_ruins_test_chozo_wall_bg_256x256.png": dict(split_row=8, split_tile=256, opaque=True),
    "before_ruins_test_right_wall_256x192.png": dict(max_cb_tiles=768),
    "before_ruins_test_young_samus_256x192.png": dict(max_cb_tiles=768),
}

# Cutscenes handled by dedicated custom packers below (skipped in the generic audit loop).
CUSTOM_PACKED_PNGS = {
    "before_ruins_test_samus_close_up_256x192.png",
}

# Cutscenes whose original GBA assets already fill all 32x32 tiles cleanly (no margin
# packing needed). Restored verbatim from data/ so re-running this script
# never corrupts them:
# - statue_opening_room_256x256.png: sStatueOpeningRoomGfx is loaded at VRAM +0x1800
#   (tile_offset=192) and shared by BG1 (room.tt) and BG2 (3effc8.tt); both tilemaps
#   are already full 32x32 Nintendo art centered with HOFS=+16 (GBA) / +8 (NDS).
RESTORE_RAW_PNGS = {
    "statue_opening_room_256x256.png",
}


def pack_cutscene_4bpp(
    png_name: str,
    rel_dir: str,
    gfx_name: str,
    tt_name: str,
    pal_rel: str,
    allowed_banks: list,
    orig_w_tiles: int,
    orig_h_tiles: int,
    pad_l_tiles: int,
    pad_t_tiles: int,
    pal_offset: int = 0,
    tile_offset: int = 0,
    dedup_interior: bool = True,
    max_cb_tiles: int = 1024,
    use_pal0_as_transparent: bool = False,
    protect_tts: list = None,
    mirror_margin_tts: list = None,
    extra_margin_tiles: list = None,
    split_row: int = None,
    split_tile: int = None,
    gfx_as_u8: bool = False,
    reserve_tile0: bool = False,
    opaque: bool = False,
    clear_offscreen_rows: bool = False,
):
    protect_tts = protect_tts or []
    mirror_margin_tts = mirror_margin_tts or []
    extra_margin_set = set(extra_margin_tiles or [])

    tt_raw = decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/{tt_name}", "rb").read())
    n_tt = len(tt_raw) // 2
    assert n_tt in (1024, 2048), f"Unexpected tiletable size {n_tt} for {rel_dir}/{tt_name}"
    tt_h = n_tt // 32
    tt = list(struct.unpack(f"<{n_tt}H", tt_raw))
    gfx = bytearray(decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/{gfx_name}", "rb").read()))
    pal256 = [c[:3] for c in load_pal(pal_rel, pal_offset)]

    protected_globals = set()
    mirror_loaded = {}
    for sec_name in set(protect_tts + mirror_margin_tts):
        sec_raw = decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/{sec_name}", "rb").read())
        sec_n = len(sec_raw) // 2
        sec_tt = list(struct.unpack(f"<{sec_n}H", sec_raw))
        for v in sec_tt:
            protected_globals.add(v & 0x3FF)
        if sec_name in mirror_margin_tts:
            mirror_loaded[sec_name] = sec_tt

    if dedup_interior:
        orig_n_tiles = len(gfx) // 32
        new_gfx = bytearray(orig_n_tiles * 32)
        used_local = set()
        bytes_to_global = {}
        old_to_new = {}

        for g in sorted(protected_globals):
            l = g - tile_offset
            if 0 <= l < orig_n_tiles:
                tb = bytes(gfx[l * 32 : (l + 1) * 32])
                new_gfx[l * 32 : (l + 1) * 32] = tb
                used_local.add(l)
                old_to_new[g] = g
                if tb not in bytes_to_global:
                    bytes_to_global[tb] = g

        next_l = 0
        def alloc_local():
            nonlocal next_l
            while next_l in used_local:
                next_l += 1
            used_local.add(next_l)
            return next_l

        if 0 not in used_local and orig_n_tiles > 0:
            l0 = alloc_local()
            t0 = bytes(gfx[0:32])
            new_gfx[l0 * 32 : (l0 + 1) * 32] = t0
            bytes_to_global[t0] = tile_offset + l0
            old_to_new[tile_offset] = tile_offset + l0

        if split_row is not None:
            next_top = 0
            next_bot = split_tile - tile_offset

            def alloc_in_range(is_bot):
                nonlocal next_top, next_bot
                if is_bot:
                    while next_bot in used_local:
                        next_bot += 1
                    used_local.add(next_bot)
                    return next_bot
                while next_top in used_local:
                    next_top += 1
                used_local.add(next_top)
                return next_top

            for part_idx, (r_start, r_end) in enumerate(((0, split_row), (split_row, orig_h_tiles))):
                is_bot = (part_idx == 1)
                part_b2g = {}
                part_o2n = {}
                for r in range(r_start, r_end):
                    for c in range(orig_w_tiles):
                        if (c, r) in extra_margin_set:
                            continue
                        e = tt[r * 32 + c]
                        tid = e & 0x3FF
                        if tid not in part_o2n:
                            l_old = tid - tile_offset
                            if 0 <= l_old < orig_n_tiles:
                                tb = bytes(gfx[l_old * 32 : (l_old + 1) * 32])
                                if tb in part_b2g:
                                    part_o2n[tid] = part_b2g[tb]
                                else:
                                    l_new = alloc_in_range(is_bot)
                                    if (l_new + 1) * 32 > len(new_gfx):
                                        new_gfx.extend(b"\x00" * ((l_new + 1) * 32 - len(new_gfx)))
                                    new_gfx[l_new * 32 : (l_new + 1) * 32] = tb
                                    g_new = tile_offset + l_new
                                    part_b2g[tb] = g_new
                                    part_o2n[tid] = g_new
                            else:
                                part_o2n[tid] = tid
                        tt[r * 32 + c] = (e & 0xFC00) | part_o2n[tid]
        else:
            for r in range(orig_h_tiles):
                for c in range(orig_w_tiles):
                    if (c, r) in extra_margin_set:
                        continue
                    e = tt[r * 32 + c]
                    tid = e & 0x3FF
                    if tid not in old_to_new:
                        l_old = tid - tile_offset
                        if 0 <= l_old < orig_n_tiles:
                            tb = bytes(gfx[l_old * 32 : (l_old + 1) * 32])
                            if tb in bytes_to_global:
                                old_to_new[tid] = bytes_to_global[tb]
                            else:
                                l_new = alloc_local()
                                new_gfx[l_new * 32 : (l_new + 1) * 32] = tb
                                g_new = tile_offset + l_new
                                bytes_to_global[tb] = g_new
                                old_to_new[tid] = g_new
                        else:
                            old_to_new[tid] = tid
                    tt[r * 32 + c] = (e & 0xFC00) | old_to_new[tid]
        gfx = new_gfx

    used_global = set(protected_globals)
    if reserve_tile0:
        used_global.add(tile_offset)
    for r in range(orig_h_tiles):
        for c in range(orig_w_tiles):
            if (c, r) in extra_margin_set:
                continue
            used_global.add(tt[r * 32 + c] & 0x3FF)
    if not dedup_interior:
        for t in range(tile_offset, tile_offset + len(gfx) // 32):
            used_global.add(t)

    free_global = [t for t in range(tile_offset, max_cb_tiles) if t not in used_global]

    import re
    border_name = re.sub(r"_\d+x\d+\.png$", "_borders.png", png_name)
    border_path = os.path.join(PNG_DIR, border_name)
    src_path = border_path if os.path.exists(border_path) else os.path.join(PNG_DIR, png_name)
    img = Image.open(src_path).convert("RGB")
    tw, th = img.size[0] // 8, img.size[1] // 8
    arr = np.array(img, dtype=np.float32)

    ci0_rgb = pal256[0] if use_pal0_as_transparent else (0, 0, 0)
    if opaque:
        # Never allow transparent index 0 in opaque background border tiles
        bank_pals = {
            b: np.array([pal256[b * 16 + i] for i in range(1, 16)], dtype=np.float32)
            for b in allowed_banks
        }
    else:
        bank_pals = {
            b: np.array([ci0_rgb] + [pal256[b * 16 + i] for i in range(1, 16)], dtype=np.float32)
            for b in allowed_banks
        }

    records = []
    for sy in range(th):
        for sx in range(tw):
            tm_x = (sx - pad_l_tiles) % 32
            tm_y = (sy - pad_t_tiles) % tt_h
            if (
                pad_l_tiles <= sx < pad_l_tiles + orig_w_tiles
                and pad_t_tiles <= sy < pad_t_tiles + orig_h_tiles
                and (tm_x, tm_y) not in extra_margin_set
            ):
                continue
            tile_f = arr[sy * 8 : (sy + 1) * 8, sx * 8 : (sx + 1) * 8].reshape(64, 3)

            best_b = allowed_banks[0]
            best_err = 1e18
            best_idx = None
            for b in allowed_banks:
                bp = bank_pals[b]
                diff = tile_f[:, None, :] - bp[None, :, :]
                dists = 2.0 * diff[:, :, 0] ** 2 + 4.0 * diff[:, :, 1] ** 2 + 3.0 * diff[:, :, 2] ** 2
                idx = np.argmin(dists, axis=1)
                err = float(np.sum(dists[np.arange(64), idx]))
                if err < best_err:
                    best_err = err
                    best_b = b
                    best_idx = idx

            if opaque:
                indices = [int(i) + 1 for i in best_idx]
            else:
                indices = [int(i) for i in best_idx]
            qrgb = [ci0_rgb if i == 0 else pal256[best_b * 16 + i] for i in indices]
            records.append(((tm_x, tm_y), best_b, indices, qrgb))

    if split_row is not None:
        parts = [
            ([rec for rec in records if rec[0][1] < split_row], [t for t in free_global if t < split_tile]),
            ([rec for rec in records if rec[0][1] >= split_row], [t for t in free_global if t >= split_tile]),
        ]
    else:
        parts = [(records, free_global)]

    total_unique = 0
    for part_records, part_free in parts:
        unique, mapping = cluster_tiles(part_records, len(part_free))
        total_unique += len(unique)
        if unique:
            max_local = max(part_free[ui] - tile_offset for ui in range(len(unique)))
            if (max_local + 1) * 32 > len(gfx):
                gfx.extend(b"\x00" * ((max_local + 1) * 32 - len(gfx)))
            for ui, (_, indices, _) in enumerate(unique):
                local_tid = part_free[ui] - tile_offset
                gfx[local_tid * 32 : (local_tid + 1) * 32] = tile_to_4bpp(indices)

        for (tm_x, tm_y), (ui, fb) in mapping.items():
            bank = unique[ui][0]
            entry = (bank << 12) | fb | part_free[ui]
            tt[tm_y * 32 + tm_x] = entry
            for sec_tt in mirror_loaded.values():
                sec_tt[tm_y * 32 + tm_x] = entry

    print(f"  {png_name:48s}: {len(records):3d} margin -> {total_unique:3d}/{len(free_global):3d} slots (max_cb={max_cb_tiles})")

    if clear_offscreen_rows:
        visible_rows = {(sy - pad_t_tiles) % tt_h for sy in range(th)}
        for r in range(tt_h):
            if r not in visible_rows:
                for c in range(32):
                    tt[r * 32 + c] = 0

    all_used_tids = [tt[i] & 0x3FF for i in range(n_tt)] + list(protected_globals) + [tile_offset]
    max_used_global = max(all_used_tids)
    assert max_used_global < max_cb_tiles, f"Tile overflow for {png_name}: {max_used_global} >= {max_cb_tiles}"
    needed_bytes = (max_used_global - tile_offset + 1) * 32
    if len(gfx) < needed_bytes:
        gfx.extend(b"\x00" * (needed_bytes - len(gfx)))
    else:
        gfx = gfx[:needed_bytes]

    gfx_comp = compress_lz77(bytes(gfx))
    assert decompress_lz77(gfx_comp) == bytes(gfx)
    gfx_inc_path = f"{INC_DIR}/{rel_dir}/{gfx_name}.inc"
    if gfx_as_u8:
        os.makedirs(os.path.dirname(gfx_inc_path), exist_ok=True)
        with open(gfx_inc_path, "w") as f:
            f.write(",".join(f"{b}u" for b in gfx_comp))
        n_gfx = len(gfx_comp)
    else:
        n_gfx = write_u32_inc(gfx_inc_path, gfx_comp)

    tt_bytes = struct.pack(f"<{n_tt}H", *tt)
    tt_comp = compress_lz77(tt_bytes)
    assert decompress_lz77(tt_comp) == tt_bytes
    n_tt_u32 = write_u32_inc(f"{INC_DIR}/{rel_dir}/{tt_name}.inc", tt_comp)

    for sec_name, sec_tt in mirror_loaded.items():
        sec_bytes = struct.pack(f"<{len(sec_tt)}H", *sec_tt)
        sec_comp = compress_lz77(sec_bytes)
        assert decompress_lz77(sec_comp) == sec_bytes
        write_u32_inc(f"{INC_DIR}/{rel_dir}/{sec_name}.inc", sec_comp)

    unit = "u8s" if gfx_as_u8 else "u32s"
    print(f"    -> {rel_dir}/{gfx_name}.inc ({n_gfx} {unit}, {len(gfx)//32} tiles) + {tt_name}.inc ({n_tt_u32} u32s)" +
          (f" + {len(mirror_loaded)} mirrored tt(s)" if mirror_loaded else ""))


def pack_ridley_landing_landfall_tts():
    """Extend Ridley Landing landfall BG1 (3b5168.tt) and BG0 (cutscene_zebes_ground.tt) to 256x512
    so cols 30..31 and bottom rows 32..35 have no margin holes and rows 36..63 stay transparent (no top wrap)."""
    rel_dir = "cutscenes/ridley_landing"
    for tt_name in ("3b5168.tt", "cutscene_zebes_ground.tt"):
        tt_raw = decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/{tt_name}", "rb").read())
        orig = list(struct.unpack("<1024H", tt_raw))
        # Build 32x64 (2048 entries): SB0 = rows 0..31, SB1 = rows 32..63
        ext = [0] * 2048
        for r in range(32):
            row = orig[r * 32 : (r + 1) * 32]
            # Mirror col 29 -> col 30 (right 8px) and col 0 -> col 31 (left 8px) with H-flip
            if (row[29] & 0x3FF) != 0:
                row[30] = row[29] ^ 0x0400
            if (row[0] & 0x3FF) != 0:
                row[31] = row[0] ^ 0x0400
            ext[r * 32 : (r + 1) * 32] = row
        # Continue row 31 solid base into rows 32..35 (SB1 rows 0..3) to cover NDS bottom 16px + shake
        row31 = ext[31 * 32 : 32 * 32]
        for r in range(32, 36):
            ext[r * 32 : (r + 1) * 32] = row31
        tt_bytes = struct.pack("<2048H", *ext)
        tt_comp = compress_lz77(tt_bytes)
        assert decompress_lz77(tt_comp) == tt_bytes
        n_u32 = write_u32_inc(f"{INC_DIR}/{rel_dir}/{tt_name}.inc", tt_comp)
        print(f"  {rel_dir + '/' + tt_name:48s}: extended to 32x64 -> {rel_dir}/{tt_name}.inc ({n_u32} u32s)")


def pack_mother_brain_glass_tt():
    """Extend Mother Brain eye-opening glass reflection tiletable (vertical streaks) across all 32 rows."""
    rel_dir = "cutscenes/mother_brain_close_up"
    tt_raw = decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/glass.tt", "rb").read())
    tt = list(struct.unpack("<1024H", tt_raw))
    row0 = tt[0:32]
    for r in range(20, 32):
        tt[r * 32 : (r + 1) * 32] = row0
    tt_bytes = struct.pack("<1024H", *tt)
    tt_comp = compress_lz77(tt_bytes)
    assert decompress_lz77(tt_comp) == tt_bytes
    n_u32 = write_u32_inc(f"{INC_DIR}/{rel_dir}/glass.tt.inc", tt_comp)
    print(f"  {'mother_brain_close_up/glass.tt':48s}: extended rows 20..31 -> {rel_dir}/glass.tt.inc ({n_u32} u32s)")


def pack_ridley_mothership_oam():
    """Pack extended left/right (8x64) and top (256x16) Mother Ship OAM border tiles into ship.gfx.lz.inc."""
    rel_dir = "cutscenes/ridley_in_space"
    border_path = os.path.join(PNG_DIR, "ridley_in_space_mother_ship_borders.png")
    if not os.path.exists(border_path):
        return

    gfx = bytearray(decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/ship.gfx.lz", "rb").read()))
    pal0 = np.array([c[:3] for c in load_pal(f"{rel_dir}/ships.pal", 0)[:16]], dtype=np.float32)

    img = Image.open(border_path).convert("RGB")
    assert img.size == (256, 112), f"Expected 256x112 border PNG, got {img.size}"
    arr = np.array(img, dtype=np.float32)

    def quant_tile(px_x, px_y):
        tile_f = arr[px_y : px_y + 8, px_x : px_x + 8].reshape(64, 3)
        diff = tile_f[:, None, :] - pal0[None, :, :]
        dists = 2.0 * diff[:, :, 0] ** 2 + 4.0 * diff[:, :, 1] ** 2 + 3.0 * diff[:, :, 2] ** 2
        idx = [int(i) for i in np.argmin(dists, axis=1)]
        return tile_to_4bpp(idx)

    # Extend from 18 rows (576 tiles) to 22 rows (704 tiles, 0x000..0x2BF) for the 256x16 top strip.
    # Keep rows 18..19 (0x240..0x27F) zeroed because LeftBlueShip (0x180) and RightBlueShip (0x188)
    # 64x64 OAMs span rows 12..19 and sample them.
    needed_bytes = 22 * 32 * 32
    if len(gfx) < needed_bytes:
        gfx.extend(b"\x00" * (needed_bytes - len(gfx)))

    # Left 8x64 border (canvas x=0, y=16..79) -> unused OBJ VRAM col 0, rows 0..7 (0x000, 0x020, ..., 0x0E0)
    for ty in range(8):
        tid = ty * 32 + 0
        gfx[tid * 32 : (tid + 1) * 32] = quant_tile(0, 16 + ty * 8)

    # Right 8x64 border (canvas x=248, y=16..79) -> unused OBJ VRAM col 1, rows 0..7 (0x001, 0x021, ..., 0x0E1)
    for ty in range(8):
        tid = ty * 32 + 1
        gfx[tid * 32 : (tid + 1) * 32] = quant_tile(248, 16 + ty * 8)

    # Top 256x16 border (canvas x=0..255, y=0..15) -> rows 20..21 (0x280..0x2BF)
    for ty in range(2):
        for tx in range(32):
            tid = (20 + ty) * 32 + tx
            gfx[tid * 32 : (tid + 1) * 32] = quant_tile(tx * 8, ty * 8)

    gfx_comp = compress_lz77(bytes(gfx))
    assert decompress_lz77(gfx_comp) == bytes(gfx)
    out_path = f"{INC_DIR}/{rel_dir}/ship.gfx.lz.inc"
    n_gfx = write_u32_inc(out_path, gfx_comp)
    print(f"  {'ridley_in_space_mother_ship_borders.png':48s}: 80 OAM border tiles -> {rel_dir}/ship.gfx.lz.inc ({n_gfx} u32s, {len(gfx)//32} tiles)")


def pack_ridley_spawn_samus_oam():
    """Pack extended bottom (128x8) Samus OAM border tiles into samus_and_ridley.gfx.lz.inc."""
    rel_dir = "cutscenes/ridley_spawn"
    border_path = os.path.join(PNG_DIR, "ridley_spawn_samus_borders.png")
    if not os.path.exists(border_path):
        return

    gfx = bytearray(decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/samus_and_ridley.gfx.lz", "rb").read()))
    pal1 = np.array([c[:3] for c in load_pal(f"{rel_dir}/samus.pal", 0)[16:32]], dtype=np.float32)

    img = Image.open(border_path).convert("RGBA")
    assert img.size == (128, 136), f"Expected 128x136 border PNG, got {img.size}"
    arr = np.array(img, dtype=np.float32)

    def quant_tile(px_x, px_y):
        tile_rgba = arr[px_y : px_y + 8, px_x : px_x + 8].reshape(64, 4)
        idx = []
        for p in range(64):
            if tile_rgba[p, 3] < 128.0:
                idx.append(0)
            else:
                diff = tile_rgba[p, :3] - pal1[1:]
                dists = 2.0 * diff[:, 0] ** 2 + 4.0 * diff[:, 1] ** 2 + 3.0 * diff[:, 2] ** 2
                idx.append(int(np.argmin(dists)) + 1)
        return tile_to_4bpp(idx)

    # Extend from 19 rows (608 tiles) to 21 rows (672 tiles, 0x000..0x29F).
    # Keep row 19 (0x260..0x27F) zeroed because RidleyFlyingReflection 64x32 OAMs at 0x200..0x210 sample it.
    needed_bytes = 21 * 32 * 32
    if len(gfx) < needed_bytes:
        gfx.extend(b"\x00" * (needed_bytes - len(gfx)))

    # Bottom 128x8 border (canvas x=0..127, y=128..135) -> row 20 (0x280..0x28F)
    for tx in range(16):
        tid = 20 * 32 + tx
        gfx[tid * 32 : (tid + 1) * 32] = quant_tile(tx * 8, 128)

    gfx_comp = compress_lz77(bytes(gfx))
    assert decompress_lz77(gfx_comp) == bytes(gfx)
    out_path = f"{INC_DIR}/{rel_dir}/samus_and_ridley.gfx.lz.inc"
    n_gfx = write_u32_inc(out_path, gfx_comp)
    print(f"  {'ridley_spawn_samus_borders.png':48s}: 16 OAM border tiles -> {rel_dir}/samus_and_ridley.gfx.lz.inc ({n_gfx} u32s, {len(gfx)//32} tiles)")


def pack_before_ruins_test_young_samus_and_grey_voice():
    """Pack 256x64 expanded BG2 young_samus_and_grey_voice (8px L/R borders) into <=256 tiles (tile 0 transparent)."""
    rel_dir = "cutscenes/before_ruins_test"
    border_path = os.path.join(PNG_DIR, "before_ruins_test_young_samus_and_grey_voice_borders.png")
    if not os.path.exists(border_path):
        return
    pack_cutscene_4bpp(
        png_name="before_ruins_test_young_samus_and_grey_voice_256x64.png",
        rel_dir=rel_dir,
        gfx_name="young_samus_and_grey_voice.gfx.lz",
        tt_name="young_samus_and_grey_voice.tt",
        pal_rel=f"{rel_dir}/chozo_wall.pal",
        allowed_banks=[0, 1, 2, 3, 4],
        orig_w_tiles=30,
        orig_h_tiles=8,
        pad_l_tiles=1,
        pad_t_tiles=0,
        max_cb_tiles=256,
        reserve_tile0=True,
        opaque=True,
    )


def pack_before_ruins_test_young_samus_and_grey_voice_close_up():
    """Pack 336x192 expanded BG1 young_samus_and_grey_voice_close_up (512x256 2-SB tilemap, max 768 tiles)."""
    rel_dir = "cutscenes/before_ruins_test"
    border_path = os.path.join(PNG_DIR, "before_ruins_test_young_samus_and_grey_voice_close_up_borders.png")
    if not os.path.exists(border_path):
        return

    tt_raw = decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/young_samus_and_grey_voice_close_up.tt", "rb").read())
    tt = list(struct.unpack("<2048H", tt_raw))
    gfx = bytearray(decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/young_samus_and_grey_voice_close_up.gfx.lz", "rb").read()))
    pal256 = [c[:3] for c in load_pal(f"{rel_dir}/chozo_wall.pal", 0)]
    allowed_banks = [5, 6, 7]
    max_cb_tiles = 768

    def sb_idx(tx, ty):
        return (tx // 32) * 1024 + ty * 32 + (tx % 32)

    orig_n_tiles = len(gfx) // 32
    new_gfx = bytearray()
    bytes_to_tid = {}
    old_to_new = {}
    # Reserve tile 0
    t0 = bytes(gfx[0:32])
    new_gfx.extend(t0)
    bytes_to_tid[t0] = 0
    old_to_new[0] = 0

    for ty in range(20):
        for tx in range(40):
            idx = sb_idx(tx, ty)
            e = tt[idx]
            tid = e & 0x3FF
            if tid not in old_to_new:
                tb = bytes(gfx[tid * 32 : (tid + 1) * 32])
                if tb in bytes_to_tid:
                    old_to_new[tid] = bytes_to_tid[tb]
                else:
                    nt = len(new_gfx) // 32
                    new_gfx.extend(tb)
                    bytes_to_tid[tb] = nt
                    old_to_new[tid] = nt
            tt[idx] = (e & 0xFC00) | old_to_new[tid]

    next_free = len(new_gfx) // 32
    free_slots = list(range(next_free, max_cb_tiles))

    img = Image.open(border_path).convert("RGB")
    assert img.size == (336, 192), f"Expected 336x192, got {img.size}"
    arr = np.array(img, dtype=np.float32)
    bank_pals = {
        b: np.array([(0, 0, 0)] + [pal256[b * 16 + i] for i in range(1, 16)], dtype=np.float32)
        for b in allowed_banks
    }

    records = []
    for sy in range(24):
        for sx in range(42):
            if 1 <= sx < 41 and 2 <= sy < 22:
                continue
            tm_x = (sx - 1) % 64
            tm_y = (sy - 2) % 32
            tile_f = arr[sy * 8 : (sy + 1) * 8, sx * 8 : (sx + 1) * 8].reshape(64, 3)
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
            qrgb = [(0, 0, 0) if i == 0 else pal256[best_b * 16 + i] for i in indices]
            records.append(((tm_x, tm_y), best_b, indices, qrgb))

    unique, mapping = cluster_tiles(records, len(free_slots))
    print(f"  {'before_ruins_test_ysgv_close_up_336x192.png':48s}: {len(records):3d} margin -> {len(unique):3d}/{len(free_slots):3d} slots (max_cb={max_cb_tiles})")
    for ui, (_, indices, _) in enumerate(unique):
        new_gfx.extend(tile_to_4bpp(indices))
    for (tm_x, tm_y), (ui, fb) in mapping.items():
        bank = unique[ui][0]
        tt[sb_idx(tm_x, tm_y)] = (bank << 12) | fb | free_slots[ui]

    assert len(new_gfx) // 32 <= max_cb_tiles
    gfx_comp = compress_lz77(bytes(new_gfx))
    assert decompress_lz77(gfx_comp) == bytes(new_gfx)
    n_gfx = write_u32_inc(f"{INC_DIR}/{rel_dir}/young_samus_and_grey_voice_close_up.gfx.lz.inc", gfx_comp)
    tt_bytes = struct.pack("<2048H", *tt)
    tt_comp = compress_lz77(tt_bytes)
    assert decompress_lz77(tt_comp) == tt_bytes
    n_tt = write_u32_inc(f"{INC_DIR}/{rel_dir}/young_samus_and_grey_voice_close_up.tt.inc", tt_comp)
    print(f"    -> {rel_dir}/young_samus_and_grey_voice_close_up.gfx.lz.inc ({n_gfx} u32s, {len(new_gfx)//32} tiles) + .tt.inc ({n_tt} u32s)")


def pack_before_ruins_test_samus_close_up_all():
    """Pack all 3 shared-charblock Stage 3 Samus close-up layers (eyes_opened, eyes_closed, outline) into <=1024 tiles."""
    rel_dir = "cutscenes/before_ruins_test"
    layers = [
        ("samus_close_up_eyes_opened.tt", "before_ruins_test_samus_close_up_borders.png", [5, 6, 7, 8, 9], True),
        ("samus_close_up_eyes_closed.tt", "before_ruins_test_samus_close_up_eyes_closed_borders.png", [0, 1, 2, 3, 4, 6, 8], True),
        ("samus_close_up_outline.tt", "before_ruins_test_samus_close_up_outline_borders.png", [10], False),
    ]
    for _, bname, _, _ in layers:
        if not os.path.exists(os.path.join(PNG_DIR, bname)):
            return

    orig_gfx = decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/samus_close_up.gfx.lz", "rb").read())
    pal256 = [c[:3] for c in load_pal(f"{rel_dir}/samus_close_up.pal", 0)]
    max_cb_tiles = 1024

    new_gfx = bytearray(b"\x00" * 32)  # tile 0 = strictly transparent
    bytes_to_tid = {b"\x00" * 32: 0}
    tts = {}

    for tt_name, _, _, _ in layers:
        tt_raw = decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/{tt_name}", "rb").read())
        tt = list(struct.unpack("<1024H", tt_raw))
        for r in range(20):
            for c in range(30):
                e = tt[r * 32 + c]
                tid = e & 0x3FF
                tb = orig_gfx[tid * 32 : (tid + 1) * 32]
                if tb not in bytes_to_tid:
                    nt = len(new_gfx) // 32
                    new_gfx.extend(tb)
                    bytes_to_tid[tb] = nt
                tt[r * 32 + c] = (e & 0xFC00) | bytes_to_tid[tb]
        tts[tt_name] = tt

    next_free = len(new_gfx) // 32
    free_slots = list(range(next_free, max_cb_tiles))

    records = []
    for tt_name, bname, allowed_banks, use_pal0_trans in layers:
        img = Image.open(os.path.join(PNG_DIR, bname)).convert("RGB")
        assert img.size == (256, 192), f"Expected 256x192 for {bname}, got {img.size}"
        arr = np.array(img, dtype=np.float32)
        ci0_rgb = pal256[0] if use_pal0_trans else (0, 0, 0)
        bank_pals = {
            b: np.array([ci0_rgb] + [pal256[b * 16 + i] for i in range(1, 16)], dtype=np.float32)
            for b in allowed_banks
        }
        tt = tts[tt_name]
        for sy in range(24):
            for sx in range(32):
                if 1 <= sx < 31 and 2 <= sy < 22:
                    continue
                tm_x = (sx - 1) % 32
                tm_y = (sy - 2) % 32
                tile_f = arr[sy * 8 : (sy + 1) * 8, sx * 8 : (sx + 1) * 8].reshape(64, 3)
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
                if use_pal0_trans and all(i == 0 for i in indices):
                    tt[tm_y * 32 + tm_x] = 0
                    continue
                qrgb = [ci0_rgb if i == 0 else pal256[best_b * 16 + i] for i in indices]
                records.append(((tt_name, tm_x, tm_y), best_b, indices, qrgb))

    unique, mapping = cluster_tiles(records, len(free_slots))
    print(f"  {'before_ruins_test_samus_close_up (3 layers)':48s}: {len(records):3d} non-empty margin -> {len(unique):3d}/{len(free_slots):3d} slots (max_cb={max_cb_tiles})")
    for ui, (_, indices, _) in enumerate(unique):
        new_gfx.extend(tile_to_4bpp(indices))
    for (tt_name, tm_x, tm_y), (ui, fb) in mapping.items():
        bank = unique[ui][0]
        tts[tt_name][tm_y * 32 + tm_x] = (bank << 12) | fb | free_slots[ui]

    assert len(new_gfx) // 32 <= max_cb_tiles, f"Samus close-up tile overflow: {len(new_gfx)//32}"
    gfx_comp = compress_lz77(bytes(new_gfx))
    assert decompress_lz77(gfx_comp) == bytes(new_gfx)
    n_gfx = write_u32_inc(f"{INC_DIR}/{rel_dir}/samus_close_up.gfx.lz.inc", gfx_comp)
    for tt_name, tt in tts.items():
        tt_bytes = struct.pack("<1024H", *tt)
        tt_comp = compress_lz77(tt_bytes)
        assert decompress_lz77(tt_comp) == tt_bytes
        write_u32_inc(f"{INC_DIR}/{rel_dir}/{tt_name}.inc", tt_comp)
    print(f"    -> {rel_dir}/samus_close_up.gfx.lz.inc ({n_gfx} u32s, {len(new_gfx)//32} tiles) + 3 tiletables")


def main():
    audit = json.load(open(AUDIT_JSON))
    cs = [x for x in audit if x["category"] == "cutscenes"]
    filters = set(sys.argv[1:])
    if filters:
        cs = [x for x in cs if os.path.basename(x["canvas_file"]) in filters or x["name"] in filters]
    print(f"=== Packing {len(cs)} In-Game Cutscene(s) ===")
    for x in cs:
        png_name = os.path.basename(x["canvas_file"])
        rel_dir = os.path.dirname(x["gfx"])
        gfx_name = os.path.basename(x["gfx"])
        tt_name = os.path.basename(x["tt"])
        if png_name in CUSTOM_PACKED_PNGS:
            continue
        if png_name in RESTORE_RAW_PNGS:
            raw_gfx = open(f"{DATA_DIR}/{rel_dir}/{gfx_name}", "rb").read()
            raw_tt = open(f"{DATA_DIR}/{rel_dir}/{tt_name}", "rb").read()
            n_gfx = write_u32_inc(f"{INC_DIR}/{rel_dir}/{gfx_name}.inc", raw_gfx)
            n_tt_u32 = write_u32_inc(f"{INC_DIR}/{rel_dir}/{tt_name}.inc", raw_tt)
            print(f"  {png_name:48s}: restored raw -> {rel_dir}/{gfx_name}.inc ({n_gfx} u32s) + {tt_name}.inc ({n_tt_u32} u32s)")
            continue
        ov = OVERRIDES.get(png_name, {})
        ow = ov.get("orig_w_tiles", x["orig_size"][0] // 8)
        oh = ov.get("orig_h_tiles", x["orig_size"][1] // 8)
        pl_tiles = ov.get("pad_l_tiles", x["padding"][0] // 8)
        pt_tiles = ov.get("pad_t_tiles", x["padding"][2] // 8)
        ov_rest = {k: v for k, v in ov.items() if k not in ("orig_w_tiles", "orig_h_tiles", "pad_l_tiles", "pad_t_tiles")}
        pack_cutscene_4bpp(
            png_name=png_name,
            rel_dir=rel_dir,
            gfx_name=gfx_name,
            tt_name=tt_name,
            pal_rel=x["pal"],
            allowed_banks=x["pal_banks"],
            orig_w_tiles=ow,
            orig_h_tiles=oh,
            pad_l_tiles=pl_tiles,
            pad_t_tiles=pt_tiles,
            **ov_rest,
        )
    if not filters or "ridley_in_space_mother_ship" in filters or "ridley_in_space_mother_ship_borders.png" in filters:
        pack_ridley_mothership_oam()
    if not filters or "mother_brain_eye_bg" in filters or "mother_brain_eye_bg_256x192.png" in filters:
        pack_mother_brain_glass_tt()
    if not filters or "ridley_landing_landfall" in filters or "ridley_landing_mothership_bg" in filters:
        pack_ridley_landing_landfall_tts()
    if not filters or "ridley_spawn_samus" in filters or "ridley_spawn_samus_borders.png" in filters:
        pack_ridley_spawn_samus_oam()
    if not filters or "before_ruins_test_young_samus_and_grey_voice" in filters:
        pack_before_ruins_test_young_samus_and_grey_voice()
    if not filters or "before_ruins_test_young_samus_and_grey_voice_close_up" in filters:
        pack_before_ruins_test_young_samus_and_grey_voice_close_up()
    if not filters or "before_ruins_test_samus_close_up" in filters:
        pack_before_ruins_test_samus_close_up_all()


if __name__ == "__main__":
    main()
