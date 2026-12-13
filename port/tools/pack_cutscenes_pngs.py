#!/usr/bin/env python3
"""
Pack ALL 26 expanded in-game cutscene PNGs from port/assets/viewport_256x192/cutscenes/
into upstream/mzm/include/extracted/data/cutscenes/.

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
DATA_DIR = os.path.join(ROOT, "upstream/mzm/data")
INC_DIR = os.path.join(ROOT, "upstream/mzm/include/extracted/data")


# Per-cutscene overrides for VRAM charblock ceilings, foreground transparency,
# protected secondary tiletables, and full-frame animation tiletables to mirror margins into.
OVERRIDES = {
    "mecha_sees_samus_256x192.png": dict(max_cb_tiles=960),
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
        max_cb_tiles=1024, protect_tts=["samus_face.tt"],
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
    "mother_brain_tank_view_256x192.png": dict(
        max_cb_tiles=1024, protect_tts=["glass.tt"],
    ),
    "getting_fully_powered_suit_bg_256x352.png": dict(max_cb_tiles=768),
    "before_ruins_test_right_wall_256x192.png": dict(max_cb_tiles=768),
    "before_ruins_test_young_samus_256x192.png": dict(max_cb_tiles=768),
    "before_ruins_test_samus_close_up_256x192.png": dict(
        max_cb_tiles=1024, use_pal0_as_transparent=True,
        protect_tts=["samus_close_up_outline.tt"],
        mirror_margin_tts=["samus_close_up_eyes_closed.tt"],
    ),
}

# Cutscenes whose original GBA assets already fill all 32x32 tiles cleanly (no margin
# packing needed). Restored verbatim from upstream/mzm/data/ so re-running this script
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
):
    protect_tts = protect_tts or []
    mirror_margin_tts = mirror_margin_tts or []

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

        for r in range(orig_h_tiles):
            for c in range(orig_w_tiles):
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
    for r in range(orig_h_tiles):
        for c in range(orig_w_tiles):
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
    bank_pals = {
        b: np.array([ci0_rgb] + [pal256[b * 16 + i] for i in range(1, 16)], dtype=np.float32)
        for b in allowed_banks
    }

    records = []
    for sy in range(th):
        for sx in range(tw):
            if pad_l_tiles <= sx < pad_l_tiles + orig_w_tiles and pad_t_tiles <= sy < pad_t_tiles + orig_h_tiles:
                continue
            tm_x = (sx - pad_l_tiles) % 32
            tm_y = (sy - pad_t_tiles) % tt_h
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

            indices = [int(i) for i in best_idx]
            qrgb = [ci0_rgb if i == 0 else pal256[best_b * 16 + i] for i in indices]
            records.append(((tm_x, tm_y), best_b, indices, qrgb))

    unique, mapping = cluster_tiles(records, len(free_global))
    print(f"  {png_name:48s}: {len(records):3d} margin -> {len(unique):3d}/{len(free_global):3d} slots (max_cb={max_cb_tiles})")

    if unique:
        max_local = max(free_global[ui] - tile_offset for ui in range(len(unique)))
        if (max_local + 1) * 32 > len(gfx):
            gfx.extend(b"\x00" * ((max_local + 1) * 32 - len(gfx)))
        for ui, (_, indices, _) in enumerate(unique):
            local_tid = free_global[ui] - tile_offset
            gfx[local_tid * 32 : (local_tid + 1) * 32] = tile_to_4bpp(indices)

    for (tm_x, tm_y), (ui, fb) in mapping.items():
        bank = unique[ui][0]
        entry = (bank << 12) | fb | free_global[ui]
        tt[tm_y * 32 + tm_x] = entry
        for sec_tt in mirror_loaded.values():
            sec_tt[tm_y * 32 + tm_x] = entry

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
    n_gfx = write_u32_inc(f"{INC_DIR}/{rel_dir}/{gfx_name}.inc", gfx_comp)

    tt_bytes = struct.pack(f"<{n_tt}H", *tt)
    tt_comp = compress_lz77(tt_bytes)
    assert decompress_lz77(tt_comp) == tt_bytes
    n_tt_u32 = write_u32_inc(f"{INC_DIR}/{rel_dir}/{tt_name}.inc", tt_comp)

    for sec_name, sec_tt in mirror_loaded.items():
        sec_bytes = struct.pack(f"<{len(sec_tt)}H", *sec_tt)
        sec_comp = compress_lz77(sec_bytes)
        assert decompress_lz77(sec_comp) == sec_bytes
        write_u32_inc(f"{INC_DIR}/{rel_dir}/{sec_name}.inc", sec_comp)

    print(f"    -> {rel_dir}/{gfx_name}.inc ({n_gfx} u32s, {len(gfx)//32} tiles) + {tt_name}.inc ({n_tt_u32} u32s)" +
          (f" + {len(mirror_loaded)} mirrored tt(s)" if mirror_loaded else ""))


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
        if png_name in RESTORE_RAW_PNGS:
            raw_gfx = open(f"{DATA_DIR}/{rel_dir}/{gfx_name}", "rb").read()
            raw_tt = open(f"{DATA_DIR}/{rel_dir}/{tt_name}", "rb").read()
            n_gfx = write_u32_inc(f"{INC_DIR}/{rel_dir}/{gfx_name}.inc", raw_gfx)
            n_tt_u32 = write_u32_inc(f"{INC_DIR}/{rel_dir}/{tt_name}.inc", raw_tt)
            print(f"  {png_name:48s}: restored raw -> {rel_dir}/{gfx_name}.inc ({n_gfx} u32s) + {tt_name}.inc ({n_tt_u32} u32s)")
            continue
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


if __name__ == "__main__":
    main()
