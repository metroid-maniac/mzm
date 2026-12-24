#!/usr/bin/env python3
"""
Pack the 10 single-tiletable 4bpp assets from escapes/, menus/ (game_over_bg),
and ending_cutscene/ into include/extracted/data/.
"""

import json
import os
import re
import struct
import sys
import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, ROOT)
from port.tools.pack_cutscenes_pngs import pack_cutscene_4bpp, AUDIT_JSON, INC_DIR, DATA_DIR
from port.tools.pack_menu_pngs import decompress_lz77, compress_lz77, write_u32_inc, tile_to_4bpp, cluster_tiles
from port.tools.export_expansion_canvases import load_pal
import port.tools.pack_cutscenes_pngs as pc

OVERRIDES = {
    "chozodia_escape_samus_in_blue_ship_256x192.png": dict(max_cb_tiles=832),
    "chozodia_escape_crater_bg_256x192.png": dict(max_cb_tiles=832, opaque=True),
    "tourian_escape_samus_in_ship_suit_256x192.png": dict(
        max_cb_tiles=896,
    ),
    "tourian_escape_samus_in_ship_suitless_256x192.png": dict(
        max_cb_tiles=896,
        opaque=True,
        mirror_margin_tts=["samus_in_her_ship_suitless.tt"],
    ),
    "tourian_escape_samus_surrounded_256x192.png": dict(max_cb_tiles=896),
    "tourian_escape_samus_looking_at_mothership_256x192.png": dict(max_cb_tiles=896),
    "game_over_bg_256x192.png": dict(
        max_cb_tiles=1024, protect_tts=["text.tt", "454520.tt"],
    ),
    "credits_chozo_wall_bottom_zoomed_256x192.png": dict(max_cb_tiles=832),
    "credits_chozo_drawing_256x192.png": dict(max_cb_tiles=832),
    "samus_posing_space_bg_256x192.png": dict(tile_offset=384, max_cb_tiles=1024),
}


def pack_chozodia_escape_flash():
    """Pack 256x192 expanded BG0 mother_ship_exploding_flash (bank 7, opaque) into tourian_escape/."""
    esc_dir = os.path.join(ROOT, "port/assets/viewport_256x192/escapes")
    bpath = os.path.join(esc_dir, "chozodia_escape_mother_ship_flash_borders.png")
    if not os.path.exists(bpath):
        return
    pc.PNG_DIR = esc_dir
    pack_cutscene_4bpp(
        png_name="chozodia_escape_mother_ship_flash_256x192.png",
        rel_dir="tourian_escape",
        gfx_name="mother_ship_exploding_flash.gfx.lz",
        tt_name="mother_ship_exploding_flash.tt",
        pal_rel="cutscenes/ridley_landing/cutscene_zebes.pal",
        allowed_banks=[7],
        orig_w_tiles=30,
        orig_h_tiles=20,
        pad_l_tiles=1,
        pad_t_tiles=2,
        max_cb_tiles=768,
        opaque=True,
        clear_offscreen_rows=True,
    )


def pack_chozodia_escape_crater_shake_rows():
    """Populate rows 29 and 22 of crater_background.tt.inc so +/-1px vertical shake never hits empty rows."""
    p = os.path.join(INC_DIR, "chozodia_escape/crater_background.tt.inc")
    if not os.path.exists(p):
        return
    txt = open(p).read()
    vals = [int(x) for x in re.findall(r"(\d+)u", txt)]
    tt = list(struct.unpack("<1024H", decompress_lz77(struct.pack(f"<{len(vals)}I", *vals))))
    tt[29 * 32 : 30 * 32] = tt[30 * 32 : 31 * 32]
    tt[22 * 32 : 23 * 32] = tt[21 * 32 : 22 * 32]
    tt_bytes = struct.pack("<1024H", *tt)
    tt_comp = compress_lz77(tt_bytes)
    assert decompress_lz77(tt_comp) == tt_bytes
    n_u32 = write_u32_inc(p, tt_comp)
    print(f"  {'chozodia_escape/crater_background.tt':48s}: filled shake rows 29 & 22 ({n_u32} u32s)")


def pack_chozodia_escape_zebes_and_sky():
    """Pack expanded 512x256 Planet Zebes (288x192) + extended starry sky sharing zebes_and_sky.gfx.lz (<=1024 tiles)."""
    esc_dir = os.path.join(ROOT, "port/assets/viewport_256x192/escapes")
    bpath = os.path.join(esc_dir, "chozodia_escape_zebes_bg_borders.png")
    if not os.path.exists(bpath):
        return
    rel_dir = "chozodia_escape"
    orig_gfx = decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/zebes_and_sky.gfx.lz", "rb").read())
    orig_z = list(struct.unpack("<1024H", decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/zebes_background.tt", "rb").read())))
    orig_s = list(struct.unpack("<1024H", decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/zebes_sky.tt", "rb").read())))
    pal256 = [c[:3] for c in load_pal(f"{rel_dir}/mission_accomplished.pal", 0)]

    new_gfx = bytearray(b"\x00" * 32)  # tile 0 = transparent
    bytes_to_tid = {b"\x00" * 32: 0}

    def remap_entry(e):
        tid = e & 0x3FF
        tb = orig_gfx[tid * 32 : (tid + 1) * 32]
        if tb not in bytes_to_tid:
            nt = len(new_gfx) // 32
            new_gfx.extend(tb)
            bytes_to_tid[tb] = nt
        return (e & 0xFC00) | bytes_to_tid[tb]

    # Remap zebes_sky (32x32) and fill top 16px (rows 30..31) by V-flipping rows 0..1
    new_s = [remap_entry(e) for e in orig_s]
    for c in range(32):
        new_s[31 * 32 + c] = new_s[0 * 32 + c] ^ 0x0800
        new_s[30 * 32 + c] = new_s[1 * 32 + c] ^ 0x0800

    # Build 512x256 (2048 entries: SB0 = x 0..31, SB1 = x 32..63) for zebes_background
    new_z = [0] * 2048
    def sb_idx(tx, ty):
        return (tx // 32) * 1024 + ty * 32 + (tx % 32)

    for ty in range(20):
        for tx in range(32):
            new_z[sb_idx(tx, ty)] = remap_entry(orig_z[ty * 32 + tx])

    free_slots = list(range(len(new_gfx) // 32, 1024))
    img = Image.open(bpath).convert("RGB")
    assert img.size == (288, 192), f"Expected 288x192, got {img.size}"
    arr = np.array(img, dtype=np.float32)
    allowed_banks = [12, 13, 14]
    ci0_rgb = (0, 248, 0)
    bank_pals = {
        b: np.array([ci0_rgb] + [pal256[b * 16 + i] for i in range(1, 16)], dtype=np.float32)
        for b in allowed_banks
    }

    records = []
    for sy in range(24):
        for sx in range(36):
            if 2 <= sx < 34 and 2 <= sy < 22:
                continue
            tm_x = (sx - 2) % 64
            tm_y = (sy - 2) % 32
            if sy < 12:
                new_z[sb_idx(tm_x, tm_y)] = 0
                continue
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
            if all(i == 0 for i in indices):
                new_z[sb_idx(tm_x, tm_y)] = 0
                continue
            qrgb = [ci0_rgb if i == 0 else pal256[best_b * 16 + i] for i in indices]
            records.append(((tm_x, tm_y), best_b, indices, qrgb))

    unique, mapping = cluster_tiles(records, len(free_slots))
    print(f"  {'chozodia_escape_zebes_bg_288x192.png':48s}: {len(records):3d} non-empty margin -> {len(unique):3d}/{len(free_slots):3d} slots (max_cb=1024)")
    for ui, (_, indices, _) in enumerate(unique):
        new_gfx.extend(tile_to_4bpp(indices))
    for (tm_x, tm_y), (ui, fb) in mapping.items():
        bank = unique[ui][0]
        new_z[sb_idx(tm_x, tm_y)] = (bank << 12) | fb | free_slots[ui]

    assert len(new_gfx) // 32 <= 1024
    gfx_comp = compress_lz77(bytes(new_gfx))
    assert decompress_lz77(gfx_comp) == bytes(new_gfx)
    n_gfx = write_u32_inc(f"{INC_DIR}/{rel_dir}/zebes_and_sky.gfx.lz.inc", gfx_comp)
    z_bytes = struct.pack("<2048H", *new_z)
    z_comp = compress_lz77(z_bytes)
    assert decompress_lz77(z_comp) == z_bytes
    n_z = write_u32_inc(f"{INC_DIR}/{rel_dir}/zebes_background.tt.inc", z_comp)
    s_bytes = struct.pack("<1024H", *new_s)
    s_comp = compress_lz77(s_bytes)
    assert decompress_lz77(s_comp) == s_bytes
    n_s = write_u32_inc(f"{INC_DIR}/{rel_dir}/zebes_sky.tt.inc", s_comp)
    print(f"    -> {rel_dir}/zebes_and_sky.gfx.lz.inc ({n_gfx} u32s, {len(new_gfx)//32} tiles) + zebes_background.tt.inc ({n_z} u32s) + zebes_sky.tt.inc ({n_s} u32s)")


def pack_chozodia_escape_samus_in_blue_ship():
    """Pack 256x192 expanded BG0 samus_in_blue_ship using mission_accomplished.pal banks 0..5 with chroma-key (0,248,0) transparency."""
    esc_dir = os.path.join(ROOT, "port/assets/viewport_256x192/escapes")
    bpath = os.path.join(esc_dir, "chozodia_escape_samus_in_blue_ship_borders.png")
    if not os.path.exists(bpath):
        return
    rel_dir = "chozodia_escape"
    orig_gfx = decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/samus_in_blue_ship.gfx.lz", "rb").read())
    tt = list(struct.unpack("<1024H", decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/samus_in_blue_ship.tt", "rb").read())))
    pal256 = [c[:3] for c in load_pal(f"{rel_dir}/mission_accomplished.pal", 0)]
    allowed_banks = [0, 1, 2, 3, 4, 5]
    max_cb_tiles = 832

    new_gfx = bytearray(b"\x00" * 32)  # tile 0 = strictly transparent
    bytes_to_tid = {b"\x00" * 32: 0}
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

    free_slots = list(range(len(new_gfx) // 32, max_cb_tiles))
    img = Image.open(bpath).convert("RGB")
    assert img.size == (256, 192), f"Expected 256x192, got {img.size}"
    arr = np.array(img, dtype=np.float32)
    ci0_rgb = (0, 248, 0)
    bank_pals = {
        b: np.array([ci0_rgb] + [pal256[b * 16 + i] for i in range(1, 16)], dtype=np.float32)
        for b in allowed_banks
    }

    records = []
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
            if all(i == 0 for i in indices):
                tt[tm_y * 32 + tm_x] = 0
                continue
            qrgb = [ci0_rgb if i == 0 else pal256[best_b * 16 + i] for i in indices]
            records.append(((tm_x, tm_y), best_b, indices, qrgb))

    unique, mapping = cluster_tiles(records, len(free_slots))
    print(f"  {'chozodia_escape_samus_in_blue_ship_256x192.png':48s}: {len(records):3d} non-empty margin -> {len(unique):3d}/{len(free_slots):3d} slots (max_cb={max_cb_tiles})")
    for ui, (_, indices, _) in enumerate(unique):
        new_gfx.extend(tile_to_4bpp(indices))
    for (tm_x, tm_y), (ui, fb) in mapping.items():
        bank = unique[ui][0]
        tt[tm_y * 32 + tm_x] = (bank << 12) | fb | free_slots[ui]

    assert len(new_gfx) // 32 <= max_cb_tiles
    gfx_comp = compress_lz77(bytes(new_gfx))
    assert decompress_lz77(gfx_comp) == bytes(new_gfx)
    n_gfx = write_u32_inc(f"{INC_DIR}/{rel_dir}/samus_in_blue_ship.gfx.lz.inc", gfx_comp)
    tt_bytes = struct.pack("<1024H", *tt)
    tt_comp = compress_lz77(tt_bytes)
    assert decompress_lz77(tt_comp) == tt_bytes
    n_tt = write_u32_inc(f"{INC_DIR}/{rel_dir}/samus_in_blue_ship.tt.inc", tt_comp)
    print(f"    -> {rel_dir}/samus_in_blue_ship.gfx.lz.inc ({n_gfx} u32s, {len(new_gfx)//32} tiles) + samus_in_blue_ship.tt.inc ({n_tt} u32s)")


def pack_samus_posing_space_bg():
    """Pack 256x192 expanded BG3 samus_posing_space_background (top/bottom 16px, opaque=True, tile_offset=384)."""
    end_dir = os.path.join(ROOT, "port/assets/viewport_256x192/ending_cutscene")
    bpath = os.path.join(end_dir, "samus_posing_space_bg_borders.png")
    if not os.path.exists(bpath):
        return
    pc.PNG_DIR = end_dir
    pack_cutscene_4bpp(
        png_name="samus_posing_space_bg_256x192.png",
        rel_dir="ending",
        gfx_name="samus_posing_space_background.gfx.lz",
        tt_name="samus_posing_space_background.tt",
        pal_rel="ending/posing.pal",
        allowed_banks=[10, 11],
        orig_w_tiles=32,
        orig_h_tiles=20,
        pad_l_tiles=0,
        pad_t_tiles=2,
        tile_offset=384,
        max_cb_tiles=1024,
        opaque=True,
        clear_offscreen_rows=True,
    )


def pack_ending_samus_posing_layers():
    """Pack 16px bottom border extensions for samus_posing_1..5 and samus_posing_suitless (<=384 tiles each, tile 0 transparent)."""
    end_dir = os.path.join(ROOT, "port/assets/viewport_256x192/ending_cutscene")
    pal256 = [c[:3] for c in load_pal("ending/posing.pal", 0)]
    ci0_rgb = (0, 248, 0)
    specs = [
        ("samus_posing_1", [0, 1, 2, 3, 4]),
        ("samus_posing_2", [0, 1, 3, 4]),
        ("samus_posing_3", [0, 1, 2, 3, 4]),
        ("samus_posing_4", [0, 1, 3, 4]),
        ("samus_posing_5", [0, 1, 3, 4]),
        ("samus_posing_suitless", [2, 5, 6, 7, 8, 9]),
    ]
    for name, allowed_banks in specs:
        bpath = os.path.join(end_dir, f"{name}_borders.png")
        if not os.path.exists(bpath):
            continue
        orig_gfx = decompress_lz77(open(f"{DATA_DIR}/ending/{name}.gfx.lz", "rb").read())
        tt = list(struct.unpack("<1024H", decompress_lz77(open(f"{DATA_DIR}/ending/{name}.tt", "rb").read())))
        new_gfx = bytearray(b"\x00" * 32)  # tile 0 = strictly transparent
        bytes_to_tid = {b"\x00" * 32: 0}
        for r in range(20):
            for c in range(32):
                e = tt[r * 32 + c]
                tid = e & 0x3FF
                tb = orig_gfx[tid * 32 : (tid + 1) * 32]
                if tb not in bytes_to_tid:
                    nt = len(new_gfx) // 32
                    new_gfx.extend(tb)
                    bytes_to_tid[tb] = nt
                tt[r * 32 + c] = (e & 0xFC00) | bytes_to_tid[tb]

        free_slots = list(range(len(new_gfx) // 32, 384))
        img = Image.open(bpath).convert("RGB")
        assert img.size == (256, 192), f"Expected 256x192 for {bpath}, got {img.size}"
        arr = np.array(img, dtype=np.float32)
        bank_pals = {
            b: np.array([ci0_rgb] + [pal256[b * 16 + i] for i in range(1, 16)], dtype=np.float32)
            for b in allowed_banks
        }

        records = []
        for sy in (22, 23):
            tm_y = sy - 2  # rows 20..21 in tilemap
            for tx in range(32):
                tile_f = arr[sy * 8 : (sy + 1) * 8, tx * 8 : (tx + 1) * 8].reshape(64, 3)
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
                if all(i == 0 for i in indices):
                    tt[tm_y * 32 + tx] = 0
                    continue
                qrgb = [ci0_rgb if i == 0 else pal256[best_b * 16 + i] for i in indices]
                records.append(((tx, tm_y), best_b, indices, qrgb))

        unique, mapping = cluster_tiles(records, len(free_slots))
        print(f"  {('ending/' + name):48s}: {len(records):2d} non-empty margin -> {len(unique):2d}/{len(free_slots):3d} slots (max_cb=384)")
        for ui, (_, indices, _) in enumerate(unique):
            new_gfx.extend(tile_to_4bpp(indices))
        for (tx, tm_y), (ui, fb) in mapping.items():
            bank = unique[ui][0]
            tt[tm_y * 32 + tx] = (bank << 12) | fb | free_slots[ui]

        assert len(new_gfx) // 32 <= 384
        gfx_comp = compress_lz77(bytes(new_gfx))
        assert decompress_lz77(gfx_comp) == bytes(new_gfx)
        n_gfx = write_u32_inc(f"{INC_DIR}/ending/{name}.gfx.lz.inc", gfx_comp)
        tt_bytes = struct.pack("<1024H", *tt)
        tt_comp = compress_lz77(tt_bytes)
        assert decompress_lz77(tt_comp) == tt_bytes
        n_tt = write_u32_inc(f"{INC_DIR}/ending/{name}.tt.inc", tt_comp)
        print(f"    -> ending/{name}.gfx.lz.inc ({n_gfx} u32s, {len(new_gfx)//32} tiles) + .tt.inc ({n_tt} u32s)")


def main():
    audit = json.load(open(AUDIT_JSON))
    items = [
        x for x in audit
        if x["category"] in ("escapes", "menus", "ending_cutscene") and "+" not in x["tt"]
    ]
    print(f"=== Packing {len(items)} 4bpp assets (escapes + game_over_bg + ending_cutscene) ===")
    for x in items:
        png_name = os.path.basename(x["canvas_file"])
        if png_name in (
            "chozodia_escape_samus_in_blue_ship_256x192.png",
            "samus_posing_space_bg_256x192.png",
            "tourian_escape_samus_surrounded_256x192.png",
            "tourian_escape_samus_looking_at_mothership_256x192.png",
        ):
            continue
        pc.PNG_DIR = os.path.dirname(os.path.join(ROOT, x["canvas_file"]))
        rel_dir = os.path.dirname(x["gfx"])
        gfx_name = os.path.basename(x["gfx"])
        tt_name = os.path.basename(x["tt"])
        ow, oh = x["orig_size"][0] // 8, x["orig_size"][1] // 8
        pl, pr, pt, pb = x["padding"]
        ov = OVERRIDES.get(png_name, {})
        pack_cutscene_4bpp(
            png_name=png_name,
            rel_dir=rel_dir,
            gfx_name=gfx_name,
            tt_name=tt_name,
            pal_rel=x["pal"],
            allowed_banks=x["pal_banks"],
            orig_w_tiles=ow,
            orig_h_tiles=oh,
            pad_l_tiles=pl // 8,
            pad_t_tiles=pt // 8,
            **ov,
        )
    pack_chozodia_escape_flash()
    pack_chozodia_escape_crater_shake_rows()
    pack_chozodia_escape_zebes_and_sky()
    pack_chozodia_escape_samus_in_blue_ship()
    pack_samus_posing_space_bg()
    pack_ending_samus_posing_layers()


if __name__ == "__main__":
    main()
