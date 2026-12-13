#!/usr/bin/env python3
"""
Audit and export transparent-border expansion canvases + untouched _orig
reference PNGs for all NDS 256x192 viewport expansion targets:

  - port/assets/viewport_256x192/intro/
  - port/assets/viewport_256x192/cutscenes/
  - port/assets/viewport_256x192/ending_cutscene/
  - port/assets/viewport_256x192/ending_artwork/

Also writes a JSON summary of dimensions, palette banks, tile slot usage,
free 4bpp tile slots, and recommended packing mode for every asset.
"""

import json
import os
import struct
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
DATA = os.path.join(ROOT, "upstream/mzm/data")
OUT_BASE = os.path.join(ROOT, "port/assets/viewport_256x192")


def decompress_lz77(data: bytes) -> bytes:
    assert data[0] == 0x10, f"Not LZ77 (header 0x{data[0]:02x})"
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
    assert len(out) == size, f"Decomp size mismatch: {len(out)} != {size}"
    return bytes(out)


def load_pal(rel_path: str, bank_offset: int = 0):
    raw = open(os.path.join(DATA, rel_path), "rb").read()
    p16 = struct.unpack(f"<{len(raw) // 2}H", raw)
    pal256 = [(0, 0, 0, 255)] * 256
    for i, c in enumerate(p16):
        idx = bank_offset * 16 + i
        if idx < 256:
            pal256[idx] = ((c & 0x1F) << 3, ((c >> 5) & 0x1F) << 3, ((c >> 10) & 0x1F) << 3, 255)
    return pal256


def load_tt(rel_path: str):
    raw = decompress_lz77(open(os.path.join(DATA, rel_path), "rb").read())
    return struct.unpack(f"<{len(raw) // 2}H", raw)


def load_gfx(rel_path: str):
    return decompress_lz77(open(os.path.join(DATA, rel_path), "rb").read())


def render_tt(tt, gfx, pal256, w_tiles, h_tiles, row_start=0, col_start=0, transparent_zero=False, tile_offset=0):
    bg = (0, 0, 0, 0) if transparent_zero else pal256[0]
    img = Image.new("RGBA", (w_tiles * 8, h_tiles * 8), bg)
    used_tiles = set()
    used_banks = set()
    for ty in range(h_tiles):
        for tx in range(w_tiles):
            idx = (row_start + ty) * 32 + (col_start + tx)
            if idx >= len(tt):
                continue
            e = tt[idx]
            tid = e & 0x3FF
            hf = bool(e & 0x400)
            vf = bool(e & 0x800)
            pbank = (e >> 12) & 0xF
            used_tiles.add(tid)
            local_tid = tid - tile_offset
            if local_tid < 0 or (local_tid + 1) * 32 > len(gfx):
                continue
            t = gfx[local_tid * 32 : (local_tid + 1) * 32]
            for py in range(8):
                sy = 7 - py if vf else py
                for px in range(8):
                    sx = 7 - px if hf else px
                    b = t[sy * 4 + sx // 2]
                    ci = (b >> 4) if (sx & 1) else (b & 0xF)
                    if ci != 0:
                        used_banks.add(pbank)
                        img.putpixel((tx * 8 + px, ty * 8 + py), pal256[pbank * 16 + ci])
                    elif not transparent_zero:
                        img.putpixel((tx * 8 + px, ty * 8 + py), pal256[0])
    return img, sorted(used_tiles), sorted(used_banks)


def save_canvas_pair(orig_img: Image.Image, subdir: str, name: str, pad_l=8, pad_r=8, pad_t=16, pad_b=16):
    out_dir = os.path.join(OUT_BASE, subdir)
    os.makedirs(out_dir, exist_ok=True)
    ow, oh = orig_img.size
    pw, ph = ow + pad_l + pad_r, oh + pad_t + pad_b

    orig_path = os.path.join(out_dir, f"{name}_orig_{ow}x{oh}.png")
    orig_img.save(orig_path)

    canvas = Image.new("RGBA", (pw, ph), (0, 0, 0, 0))
    canvas.paste(orig_img, (pad_l, pad_t))
    canvas_path = os.path.join(out_dir, f"{name}_{pw}x{ph}.png")
    canvas.save(canvas_path)
    return {
        "orig_file": os.path.relpath(orig_path, ROOT),
        "canvas_file": os.path.relpath(canvas_path, ROOT),
        "orig_size": [ow, oh],
        "target_size": [pw, ph],
        "padding": [pad_l, pad_r, pad_t, pad_b],
    }


def export_single_layer(
    records,
    subdir,
    name,
    gfx_rel,
    tt_rel,
    pal_rel,
    w_tiles=30,
    h_tiles=20,
    pad=(8, 8, 16, 16),
    max_cb_tiles=1024,
    pal_offset=0,
    tile_offset=0,
    scroll="static",
    notes="",
):
    pal256 = load_pal(pal_rel, pal_offset)
    gfx = load_gfx(gfx_rel)
    tt = load_tt(tt_rel)
    gfx_tiles = len(gfx) // 32
    img, used_tiles, used_banks = render_tt(tt, gfx, pal256, w_tiles, h_tiles, tile_offset=tile_offset)
    info = save_canvas_pair(img, subdir, name, *pad)

    pad_l, pad_r, pad_t, pad_b = pad
    margin_tiles = ((w_tiles + (pad_l + pad_r) // 8) * (h_tiles + (pad_t + pad_b) // 8)) - (w_tiles * h_tiles)
    free_slots = max(0, max_cb_tiles - gfx_tiles)
    if free_slots >= margin_tiles and (w_tiles + (pad_l + pad_r) // 8) <= 32 and (h_tiles + (pad_t + pad_b) // 8) <= 32:
        pack_mode = "4bpp_tilemap_exact"
    elif free_slots >= int(margin_tiles * 0.55) and (w_tiles + (pad_l + pad_r) // 8) <= 32 and (h_tiles + (pad_t + pad_b) // 8) <= 32:
        pack_mode = "4bpp_tilemap_clustered"
    else:
        pack_mode = "nds_mode3_8bpp_bitmap"

    rec = {
        "category": subdir,
        "name": name,
        "gfx": gfx_rel,
        "tt": tt_rel,
        "pal": pal_rel,
        "scroll": scroll,
        "gfx_tiles": gfx_tiles,
        "max_cb_tiles": max_cb_tiles,
        "free_slots": free_slots,
        "margin_tiles": margin_tiles,
        "pal_banks": used_banks,
        "pack_mode": pack_mode,
        "notes": notes,
        **info,
    }
    records.append(rec)
    print(f"[{subdir}] {name}: {info['orig_size'][0]}x{info['orig_size'][1]} -> {info['target_size'][0]}x{info['target_size'][1]} | tiles={gfx_tiles}/{max_cb_tiles} (free {free_slots}, margin {margin_tiles}) | banks={used_banks} | {pack_mode}")


def export_split_vertical(
    records,
    subdir,
    name,
    top_gfx_rel,
    top_tt_rel,
    bot_gfx_rel,
    bot_tt_rel,
    pal_rel,
    w_tiles,
    top_h_tiles,
    bot_h_tiles,
    pad=(8, 8, 16, 16),
    scroll="vertical",
    notes="",
):
    pal256 = load_pal(pal_rel)
    top_gfx, top_tt = load_gfx(top_gfx_rel), load_tt(top_tt_rel)
    bot_gfx, bot_tt = load_gfx(bot_gfx_rel), load_tt(bot_tt_rel)

    top_img, _, top_banks = render_tt(top_tt, top_gfx, pal256, w_tiles, top_h_tiles)
    bot_img, _, bot_banks = render_tt(bot_tt, bot_gfx, pal256, w_tiles, bot_h_tiles)

    full = Image.new("RGBA", (w_tiles * 8, (top_h_tiles + bot_h_tiles) * 8), pal256[0])
    full.paste(top_img, (0, 0))
    full.paste(bot_img, (0, top_h_tiles * 8))

    info = save_canvas_pair(full, subdir, name, *pad)
    gfx_tiles = len(top_gfx) // 32 + len(bot_gfx) // 32
    rec = {
        "category": subdir,
        "name": name,
        "gfx": f"{top_gfx_rel} + {bot_gfx_rel}",
        "tt": f"{top_tt_rel} + {bot_tt_rel}",
        "pal": pal_rel,
        "scroll": scroll,
        "gfx_tiles": gfx_tiles,
        "max_cb_tiles": 1664,
        "free_slots": 0,
        "margin_tiles": 0,
        "pal_banks": sorted(set(top_banks + bot_banks)),
        "pack_mode": "nds_mode3_8bpp_bitmap",
        "notes": notes,
        **info,
    }
    records.append(rec)
    print(f"[{subdir}] {name}: {info['orig_size'][0]}x{info['orig_size'][1]} -> {info['target_size'][0]}x{info['target_size'][1]} | split tiles={gfx_tiles} | banks={rec['pal_banks']} | nds_mode3_8bpp_bitmap")


def main():
    records = []

    # =========================================================================
    # 1. OPENING CUTSCENE & GAME START (data/intro/, data/close_up/)
    # =========================================================================
    export_single_layer(
        records, "intro", "samus_eye_close_up",
        "close_up/close_up.gfx.lz", "close_up/background.tt", "close_up/palette.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, pal_offset=7, tile_offset=128, scroll="static (in-game BG0 close-up + animated eyes.tt)",
        notes="Samus eye-opening scene at game start (runs during GM_INGAME via BG_PROP_CLOSE_UP; pal bank 7+, tile_offset 128; 256 free slots at 768..1023; needs BG0 offset (-8,-16) or native 256x192 alignment)",
    )
    export_single_layer(
        records, "intro", "space_background",
        "intro/space_background.gfx.lz", "intro/space_background.tt", "intro/text_and_ship.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Ship flying towards camera; 1024/1024 tiles used -> Mode 3 bitmap or tile deduplication",
    )
    export_single_layer(
        records, "intro", "samus_in_her_ship",
        "intro/samus_in_her_ship.gfx.lz", "intro/samus_in_her_ship.tt", "intro/samus_in_her_ship.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="1px shake",
        notes="288 free slots for 168 margin tiles -> fits natively in 4bpp!",
    )
    export_single_layer(
        records, "intro", "view_of_zebes",
        "intro/view_of_zebes.gfx.lz", "intro/view_of_zebes.tt", "intro/view_of_zebes.pal",
        32, 20, (0, 0, 16, 16), max_cb_tiles=1024, scroll="horizontal scroll (32 tiles wide)",
        notes="Already 256px wide (32 tiles) for horizontal scroll; only needs +16px top/bottom (64 margin tiles, 352 free!)",
    )
    export_single_layer(
        records, "intro", "mother_brain",
        "intro/mother_brain.gfx.lz", "intro/mother_brain.tt", "intro/mother_brain.pal",
        30, 32, (8, 8, 0, 0), max_cb_tiles=1024, scroll="vertical scroll (VOFS 96->0, 256px tall)",
        notes="Full 32-tile tall (256px) vertical scroll! Needs +8px left/right; check if VOFS range needs top/bottom too",
    )

    # =========================================================================
    # 2. IN-GAME CUTSCENES (data/cutscenes/)
    # =========================================================================
    # --- Enter Tourian (Metroid intro) ---
    export_single_layer(
        records, "cutscenes", "enter_tourian_bg",
        "cutscenes/enter_tourian/background.gfx.lz", "cutscenes/enter_tourian/background.tt", "cutscenes/enter_tourian/background.pal",
        32, 20, (0, 0, 16, 16), max_cb_tiles=1024, scroll="horizontal scroll",
        notes="BG3 parallax cave behind Metroid tubes; 32 tiles wide, needs +16px top/bottom (384 free slots)",
    )
    export_single_layer(
        records, "cutscenes", "enter_tourian_fg",
        "cutscenes/enter_tourian/foreground.gfx.lz", "cutscenes/enter_tourian/foreground.tt", "cutscenes/enter_tourian/background.pal",
        32, 20, (0, 0, 16, 16), max_cb_tiles=1024, scroll="horizontal scroll",
        notes="BG1 foreground Metroid tubes; 32 tiles wide, needs +16px top/bottom (384 free slots)",
    )

    # --- Mecha Ridley sees Samus ---
    export_single_layer(
        records, "cutscenes", "mecha_sees_samus",
        "cutscenes/mecha_sees_samus/metal.gfx.lz", "cutscenes/mecha_sees_samus/metal.tt", "cutscenes/mecha_sees_samus/palette.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Static 240x160 metal head; 384 free slots for 168 margin tiles -> exact 4bpp!",
    )

    # --- Ridley in Space ---
    export_single_layer(
        records, "cutscenes", "ridley_in_space_space_bg",
        "cutscenes/ridley_in_space/space_background.gfx.lz", "cutscenes/ridley_in_space/s_pace_background.tt", "cutscenes/ridley_in_space/space_background.pal",
        32, 20, (0, 0, 16, 16), max_cb_tiles=1024, scroll="slow V/H scroll",
        notes="Stage 1 & 4 BG3 deep space behind Mother Ship; 1024/1024 tiles -> Mode 3 bitmap or tile dedup",
    )
    export_single_layer(
        records, "cutscenes", "ridley_in_space_ship_interior_2",
        "cutscenes/ridley_in_space/ship_interior_2.gfx.lz", "cutscenes/ridley_in_space/ship_interior_2.tt", "cutscenes/ridley_in_space/ship_interior.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Stage 3 BG3 background behind Ridley suspicious; 384 free slots",
    )
    export_single_layer(
        records, "cutscenes", "ridley_in_space_ridley_suspicious",
        "cutscenes/ridley_in_space/ridley_suspicious.gfx.lz", "cutscenes/ridley_in_space/ridley_suspicious_eyes_open.tt", "cutscenes/ridley_in_space/ship_interior.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static (eyes open/squint crossfade)",
        notes="Stage 3 BG1/BG2 shared charblock; 384 free slots for margin tiles shared by both .tt",
    )
    export_single_layer(
        records, "cutscenes", "ridley_in_space_ship_interior_scroll",
        "cutscenes/ridley_in_space/ship_interior.gfx.lz", "cutscenes/ridley_in_space/ship_interior.tt", "cutscenes/ridley_in_space/39d910.pal",
        30, 40, (8, 8, 16, 16), max_cb_tiles=1024, scroll="vertical scroll (32x64, Y=160->0)",
        notes="Stage 2 BG3 red-alert interior; 1024/1024 tiles -> Mode 3 bitmap or margin dedup",
    )
    export_single_layer(
        records, "cutscenes", "ridley_in_space_ridley_sitting",
        "cutscenes/ridley_in_space/ridley_sitting.gfx.lz", "cutscenes/ridley_in_space/ridley_sitting.tt", "cutscenes/ridley_in_space/39d910.pal",
        30, 40, (8, 8, 16, 16), max_cb_tiles=1024, scroll="vertical scroll (32x64, Y=160->0)",
        notes="Stage 2 BG1 Ridley on throne; 768/1024 tiles (256 free slots)",
    )

    # --- Ridley Landing ---
    export_single_layer(
        records, "cutscenes", "ridley_landing_zebes_space",
        "cutscenes/ridley_landing/zebes_background.gfx.lz", "cutscenes/ridley_landing/zebes_background.tt", "cutscenes/ridley_landing/3a09d4.pal",
        32, 20, (0, 0, 16, 16), max_cb_tiles=1024, scroll="horizontal scroll",
        notes="Stage 1 BG3 Zebes in space; 32 tiles wide, needs +16px top/bottom (384 free slots)",
    )
    export_single_layer(
        records, "cutscenes", "ridley_landing_mothership_bg",
        "cutscenes/ridley_landing/cutscene_zebes_mother_ship_background.gfx.lz", "cutscenes/ridley_landing/cutscene_zebes_mother_ship_background.tt", "cutscenes/ridley_landing/cutscene_zebes.pal",
        30, 40, (8, 8, 16, 16), max_cb_tiles=1024, scroll="vertical scroll (32x64)",
        notes="Stage 2 BG3 sky/mountains during landing; 1024/1024 tiles",
    )
    export_single_layer(
        records, "cutscenes", "ridley_landing_ridley_flying",
        "cutscenes/ridley_landing/ridley_flying_background.gfx.lz", "cutscenes/ridley_landing/ridley_flying_background.tt", "cutscenes/ridley_landing/sky_background.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Stage 3 BG3 sky behind flying Ridley; 384 free slots -> exact 4bpp!",
    )

    # --- Ridley Spawn ---
    export_single_layer(
        records, "cutscenes", "ridley_spawn_bg",
        "cutscenes/ridley_spawn/background.gfx.lz", "cutscenes/ridley_spawn/background.tt", "cutscenes/ridley_spawn/background.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Stage 1 & 3 BG3 Ridley lair; 384 free slots -> exact 4bpp!",
    )
    export_single_layer(
        records, "cutscenes", "ridley_spawn_samus_helmet",
        "cutscenes/ridley_spawn/samus_helmet_face.gfx.lz", "cutscenes/ridley_spawn/samus_helmet.tt", "cutscenes/ridley_spawn/background.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Stage 2 BG1 helmet (shares CB0 with BG2 face, 64 free slots -> clustered 4bpp or Mode 3)",
    )

    # --- Other In-Game Cutscenes ---
    export_single_layer(
        records, "cutscenes", "kraid_rising_close_up",
        "cutscenes/kraid_rising/close_up.gfx.lz", "cutscenes/kraid_rising/kraid_close_up_eyes_opened.tt", "cutscenes/kraid_rising/close_up.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static (4 eye frames)",
        notes="Stage 1 Kraid face close-up; 128 free slots for 168 margin tiles -> clustered 4bpp (shared by all 4 .tt)",
    )
    export_single_layer(
        records, "cutscenes", "kraid_rising_cave_bg",
        "cutscenes/kraid_rising/cave_background.gfx.lz", "cutscenes/kraid_rising/cave_background.tt", "cutscenes/kraid_rising/rising.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="vertical shake",
        notes="Stage 2 BG3 cave; 384 free slots -> exact 4bpp!",
    )
    export_single_layer(
        records, "cutscenes", "mother_brain_tank_view",
        "cutscenes/mother_brain_close_up/tank_view.gfx.lz", "cutscenes/mother_brain_close_up/tank_view.tt", "cutscenes/mother_brain_close_up/tank_view.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Stage 1 BG3 tank view; 384 free slots -> exact 4bpp!",
    )
    export_single_layer(
        records, "cutscenes", "mother_brain_eye_bg",
        "cutscenes/mother_brain_close_up/mother_brain.gfx.lz", "cutscenes/mother_brain_close_up/mother_brain.tt", "cutscenes/mother_brain_close_up/palette.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Stage 2 BG3 Mother Brain close-up; 384 free slots -> exact 4bpp!",
    )
    export_single_layer(
        records, "cutscenes", "mother_brain_samus_bg",
        "cutscenes/mother_brain_close_up/background.gfx.lz", "cutscenes/mother_brain_close_up/background.tt", "cutscenes/mother_brain_close_up/background.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Stage 3 BG0 Tourian bg behind Samus; 384 free slots -> exact 4bpp!",
    )
    export_single_layer(
        records, "cutscenes", "samus_in_blue_ship",
        "cutscenes/samus_in_blue_ship/samus.gfx.lz", "cutscenes/samus_in_blue_ship/ship.tt", "cutscenes/samus_in_blue_ship/ship.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="horizontal shake",
        notes="BG3 cockpit; 384 free slots -> exact 4bpp!",
    )
    export_single_layer(
        records, "cutscenes", "getting_fully_powered_suit_bg",
        "cutscenes/getting_fully_powered_suit/background.gfx.lz", "cutscenes/getting_fully_powered_suit/background.tt", "cutscenes/getting_fully_powered_suit/palette.pal",
        30, 40, (8, 8, 16, 16), max_cb_tiles=1024, scroll="vertical scroll (32x64, Y=160->0)",
        notes="BG3 temple bg behind Samus; 256 free slots",
    )
    export_single_layer(
        records, "cutscenes", "before_ruins_test_left_wall",
        "cutscenes/before_ruins_test/left_side_chozo_wall.gfx.lz", "cutscenes/before_ruins_test/left_side_chozo_wall.tt", "cutscenes/before_ruins_test/chozo_wall_sides.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Stage 1 BG3 left Chozo wall; 384 free slots -> exact 4bpp!",
    )
    export_single_layer(
        records, "cutscenes", "before_ruins_test_right_wall",
        "cutscenes/before_ruins_test/right_side_chozo_wall.gfx.lz", "cutscenes/before_ruins_test/right_side_chozo_wall.tt", "cutscenes/before_ruins_test/chozo_wall_sides.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Stage 1 BG2 right Chozo wall; 384 free slots -> exact 4bpp!",
    )
    export_single_layer(
        records, "cutscenes", "before_ruins_test_chozo_wall_bg",
        "cutscenes/before_ruins_test/chozo_wall_background.gfx.lz", "cutscenes/before_ruins_test/chozo_wall_background.tt", "cutscenes/before_ruins_test/chozo_wall.pal",
        30, 32, (8, 8, 0, 0), max_cb_tiles=1024, scroll="vertical scroll (Y=0->160)",
        notes="Stage 2 BG3 Chozo wall; 1024/1024 tiles -> Mode 3 bitmap",
    )
    export_single_layer(
        records, "cutscenes", "before_ruins_test_young_samus",
        "cutscenes/before_ruins_test/young_samus_close_up.gfx.lz", "cutscenes/before_ruins_test/young_samus_close_up.tt", "cutscenes/before_ruins_test/samus_close_up.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Stage 3 BG0 young Samus close-up; 384 free slots -> exact 4bpp!",
    )
    export_single_layer(
        records, "cutscenes", "before_ruins_test_samus_close_up",
        "cutscenes/before_ruins_test/samus_close_up.gfx.lz", "cutscenes/before_ruins_test/samus_close_up_eyes_opened.tt", "cutscenes/before_ruins_test/samus_close_up.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static (eyes closed/opened/outline crossfade)",
        notes="Stage 3 BG1/2/3 adult Samus close-up; 1024/1024 tiles -> Mode 3 bitmap",
    )
    export_single_layer(
        records, "cutscenes", "statue_opening_room",
        "cutscenes/statue_opening/room.gfx.lz", "cutscenes/statue_opening/room.tt", "cutscenes/statue_opening/palette.pal",
        30, 32, (8, 8, 0, 0), max_cb_tiles=1024, tile_offset=192, scroll="vertical scroll (Y=96->0)",
        notes="BG1 Tourian statue room (gfx loaded at tile 192, 832 tiles -> 191 free slots in 0..191)",
    )

    # =========================================================================
    # 2b. ESCAPE SEQUENCES (data/tourian_escape/, data/chozodia_escape/)
    # =========================================================================
    export_single_layer(
        records, "escapes", "chozodia_escape_samus_in_blue_ship",
        "chozodia_escape/samus_in_blue_ship.gfx.lz", "chozodia_escape/samus_in_blue_ship.tt", "chozodia_escape/samus_in_blue_ship.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Chozodia escape cockpit close-up",
    )
    export_single_layer(
        records, "escapes", "chozodia_escape_crater_bg",
        "chozodia_escape/crater_background.gfx.lz", "chozodia_escape/crater_background.tt", "chozodia_escape/ship_exploding.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Chozodia escape Mother Ship crater explosion background",
    )
    export_single_layer(
        records, "escapes", "tourian_escape_samus_in_ship_suit",
        "tourian_escape/samus_in_her_ship_suit.gfx.lz", "tourian_escape/samus_in_her_ship_suit.tt", "tourian_escape/samus_in_her_ship_power_suit.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Tourian escape Samus in gunship (Power/Varia suit)",
    )
    export_single_layer(
        records, "escapes", "tourian_escape_samus_in_ship_suitless",
        "tourian_escape/samus_in_her_ship_suitless.gfx.lz", "tourian_escape/samus_in_her_ship_suitless_eyes_opened.tt", "tourian_escape/samus_in_her_ship_suitless.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Tourian escape Samus suitless in gunship",
    )
    export_single_layer(
        records, "escapes", "tourian_escape_samus_surrounded",
        "tourian_escape/samus_surrounded_background.gfx.lz", "tourian_escape/samus_surrounded_background.tt", "tourian_escape/samus_surrounded.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Tourian escape Samus surrounded by Space Pirates",
    )
    export_single_layer(
        records, "escapes", "tourian_escape_samus_looking_at_mothership",
        "tourian_escape/samus_looking_at_mother_ship.gfx.lz", "tourian_escape/samus_looking_at_mother_ship.tt", "tourian_escape/samus_looking_at_mother_ship.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="Tourian escape Samus looking up at Pirate Mother Ship",
    )

    # =========================================================================
    # 2c. MENUS (data/menus/)
    # =========================================================================
    export_single_layer(
        records, "menus", "game_over_bg",
        "menus/game_over/text_and_background.gfx.lz", "menus/game_over/background.tt", "menus/game_over/palette.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static (dynamic palette pulse)",
        notes="Game Over background behind Samus; fits directly in 4bpp!",
    )

    # =========================================================================
    # 3. ENDING CUTSCENE / CREDITS (data/ending/)
    # =========================================================================
    export_split_vertical(
        records, "ending_cutscene", "credits_chozo_wall_full",
        "ending/credits_chozo_wall_background.gfx.lz", "ending/credits_chozo_wall_background.tt",
        "ending/credits_chozo_wall_bottom.gfx.lz", "ending/credits_chozo_wall_bottom.tt",
        "ending/credits_chozo_wall.pal",
        w_tiles=30, top_h_tiles=32, bot_h_tiles=16, pad=(8, 8, 16, 16),
        scroll="vertical scroll (VOFS 0->224, 384px tall)",
        notes="BG2 (top 256px) + BG3 (bottom 128px) scrolling Chozo wall during/after credits",
    )
    export_single_layer(
        records, "ending_cutscene", "credits_chozo_wall_bottom_zoomed",
        "ending/credits_chozo_wall_bottom_zoomed.gfx.lz", "ending/credits_chozo_wall_bottom_zoomed.tt", "ending/credits_chozo_wall.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=1024, scroll="static",
        notes="BG0 zoomed wall before drawing reveal; 384 free slots -> exact 4bpp!",
    )
    export_single_layer(
        records, "ending_cutscene", "credits_chozo_drawing",
        "ending/credits_chozo_drawing.gfx.lz", "ending/credits_chozo_drawing.tt", "ending/credits_chozo_wall.pal",
        30, 20, (8, 8, 16, 16), max_cb_tiles=896, scroll="static",
        notes="BG1 young Samus Chozo drawing; 256 free slots (before SB26) -> exact 4bpp!",
    )
    export_single_layer(
        records, "ending_cutscene", "samus_posing_space_bg",
        "ending/samus_posing_space_background.gfx.lz", "ending/samus_posing_space_background.tt", "ending/posing.pal",
        32, 20, (0, 0, 16, 16), max_cb_tiles=1024, scroll="horizontal scroll (32 tiles wide)",
        notes="BG3 space bg behind Samus posing (shares CB0..1 with posing_1/3/5 -> 0 free slots, needs Mode 3 or tile dedup)",
    )

    # =========================================================================
    # 4. ENDING ARTWORK (data/ending/image_0..7)
    # =========================================================================
    for i in range(8):
        export_split_vertical(
            records, "ending_artwork", f"ending_image_{i}",
            f"ending/image_top_{i}.gfx.lz", f"ending/image_top_{i}.tt",
            f"ending/image_bottom_{i}.gfx.lz", f"ending/image_bottom_{i}.tt",
            f"ending/image_{i}.pal",
            w_tiles=30, top_h_tiles=32, bot_h_tiles=20, pad=(8, 8, 16, 16),
            scroll="vertical scroll (VOFS 256->0, 416px tall)",
            notes=f"Ending & Gallery illustration #{i} (240x416 -> 256x448); uses 1664/1664 split tiles -> NDS Mode 3 8bpp bitmap",
        )

    # =========================================================================
    # 5. FUSION GALLERY (data/fusion_gallery/image_0..12)
    # =========================================================================
    for i in range(13):
        export_split_vertical(
            records, "fusion_gallery", f"fusion_image_{i}",
            f"fusion_gallery/image_{i}_top.gfx.lz", f"fusion_gallery/image_{i}_top.tt",
            f"fusion_gallery/image_{i}_bottom.gfx.lz", f"fusion_gallery/image_{i}_bottom.tt",
            f"fusion_gallery/image_{i}.pal",
            w_tiles=30, top_h_tiles=32, bot_h_tiles=20, pad=(8, 8, 16, 16),
            scroll="vertical scroll (VOFS 256->0, 416px tall)",
            notes=f"Fusion Gallery illustration #{i} (240x416 -> 256x448); uses 1664/1664 split tiles -> NDS Mode 3 8bpp bitmap",
        )

    audit_path = os.path.join(OUT_BASE, "expansion_audit.json")
    with open(audit_path, "w") as f:
        json.dump(records, f, indent=2)
    print(f"\nExported {len(records)} asset pairs and wrote {os.path.relpath(audit_path, ROOT)}")


if __name__ == "__main__":
    main()
