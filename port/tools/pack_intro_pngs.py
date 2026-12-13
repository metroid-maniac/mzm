#!/usr/bin/env python3
"""
Pack all 5 expanded Opening Cutscene & Game Start PNGs from
port/assets/viewport_256x192/intro/ into upstream/mzm/include/extracted/:

  1. samus_eye_close_up_256x192.png -> data/close_up/close_up.gfx.lz.inc, background.tt.inc
  2. space_background_256x192.png   -> data/intro/space_background.{gfx.lz,tt}.inc
  3. samus_in_her_ship_256x192.png  -> data/intro/samus_in_her_ship.{gfx.lz,tt}.inc
  4. view_of_zebes_256x192.png      -> data/intro/view_of_zebes.{gfx.lz,tt}.inc
  5. mother_brain_256x256.png       -> data/intro/mother_brain.{gfx.lz,tt}.inc

All 5 pack losslessly into native 4bpp charblocks (deduplicating identical
32-byte tiles in the untouched interior when needed to free margin slots).
"""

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

PNG_DIR = os.path.join(ROOT, "port/assets/viewport_256x192/intro")
DATA_DIR = os.path.join(ROOT, "upstream/mzm/data")
INC_DIR = os.path.join(ROOT, "upstream/mzm/include/extracted/data")


def pack_multibank_4bpp(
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
    dedup_interior: bool = False,
    max_cb_tiles: int = 1024,
    protected_global_range: tuple = None,
    allow_transparent_zero: bool = False,
):
    tt = list(struct.unpack("<1024H", decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/{tt_name}", "rb").read())))
    gfx = bytearray(decompress_lz77(open(f"{DATA_DIR}/{rel_dir}/{gfx_name}", "rb").read()))
    pal256 = [c[:3] for c in load_pal(pal_rel, pal_offset)]

    prot_lo, prot_hi = protected_global_range if protected_global_range else (-1, -1)

    # Optionally deduplicate identical 32-byte tiles in the untouched visible interior
    # (100% lossless!) to free tile slots while keeping any protected VRAM range fixed in place.
    if dedup_interior:
        orig_n_tiles = len(gfx) // 32
        new_gfx = bytearray(orig_n_tiles * 32)
        used_local = set()
        bytes_to_global = {}
        old_to_new = {}
        # Keep protected range at exact original addresses
        for g in range(max(tile_offset, prot_lo), min(tile_offset + orig_n_tiles, prot_hi)):
            l = g - tile_offset
            new_gfx[l * 32 : (l + 1) * 32] = gfx[l * 32 : (l + 1) * 32]
            used_local.add(l)
            old_to_new[g] = g

        next_l = 0
        def alloc_local():
            nonlocal next_l
            while next_l in used_local:
                next_l += 1
            used_local.add(next_l)
            return next_l

        # Keep tile_offset + 0 intact
        if 0 not in used_local:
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

    # Determine free global tile slots (respecting max_cb_tiles and protected range)
    used_global = set()
    for r in range(orig_h_tiles):
        for c in range(orig_w_tiles):
            used_global.add(tt[r * 32 + c] & 0x3FF)
    if prot_lo >= 0:
        for g in range(prot_lo, prot_hi):
            used_global.add(g)
    if not dedup_interior:
        for t in range(tile_offset, tile_offset + len(gfx) // 32):
            used_global.add(t)

    free_global = [t for t in range(tile_offset, max_cb_tiles) if t not in used_global]

    # Load PNG (prefer border-only *_borders.png if present) and quantize each margin 8x8 tile
    import re
    border_name = re.sub(r"_\d+x\d+\.png$", "_borders.png", png_name)
    border_path = os.path.join(PNG_DIR, border_name)
    src_path = border_path if os.path.exists(border_path) else os.path.join(PNG_DIR, png_name)
    img = Image.open(src_path).convert("RGB")
    tw, th = img.size[0] // 8, img.size[1] // 8
    arr = np.array(img, dtype=np.float32)

    if allow_transparent_zero:
        bank_pals = {
            b: np.array([pal256[0]] + [pal256[b * 16 + i] for i in range(1, 16)], dtype=np.float32)
            for b in allowed_banks
        }
    else:
        # Exclude color index 0 (hardware transparent) so opaque layers such as
        # BG0 overlays (e.g. samus_eye_close_up) never get transparent holes.
        bank_pals = {
            b: np.array([pal256[b * 16 + i] for i in range(1, 16)], dtype=np.float32)
            for b in allowed_banks
        }

    records = []
    for sy in range(th):
        for sx in range(tw):
            if pad_l_tiles <= sx < pad_l_tiles + orig_w_tiles and pad_t_tiles <= sy < pad_t_tiles + orig_h_tiles:
                continue
            tm_x = (sx - pad_l_tiles) % 32
            tm_y = (sy - pad_t_tiles) % 32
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
                    best_idx = idx if allow_transparent_zero else (idx + 1)

            indices = [int(i) for i in best_idx]
            qrgb = [pal256[0] if i == 0 else pal256[best_b * 16 + i] for i in indices]
            records.append(((tm_x, tm_y), best_b, indices, qrgb))

    unique, mapping = cluster_tiles(records, len(free_global))
    print(f"  {png_name}: {len(records)} margin tiles -> {len(unique)}/{len(free_global)} unique tiles (tile_offset={tile_offset})")

    if unique:
        max_local = max(free_global[ui] - tile_offset for ui in range(len(unique)))
        if (max_local + 1) * 32 > len(gfx):
            gfx.extend(b"\x00" * ((max_local + 1) * 32 - len(gfx)))
        for ui, (_, indices, _) in enumerate(unique):
            local_tid = free_global[ui] - tile_offset
            gfx[local_tid * 32 : (local_tid + 1) * 32] = tile_to_4bpp(indices)

    for (tm_x, tm_y), (ui, fb) in mapping.items():
        bank = unique[ui][0]
        tt[tm_y * 32 + tm_x] = (bank << 12) | fb | free_global[ui]

    gfx_comp = compress_lz77(bytes(gfx))
    assert decompress_lz77(gfx_comp) == bytes(gfx)
    n_gfx = write_u32_inc(f"{INC_DIR}/{rel_dir}/{gfx_name}.inc", gfx_comp)

    tt_bytes = struct.pack("<1024H", *tt)
    tt_comp = compress_lz77(tt_bytes)
    assert decompress_lz77(tt_comp) == tt_bytes
    n_tt = write_u32_inc(f"{INC_DIR}/{rel_dir}/{tt_name}.inc", tt_comp)
    print(f"  Wrote {rel_dir}/{gfx_name}.inc ({n_gfx} u32s) and {tt_name}.inc ({n_tt} u32s)")


def main():
    print("=== Packing Batch 1: Opening Cutscene & Game Start ===")
    pack_multibank_4bpp(
        "samus_eye_close_up_256x192.png", "close_up", "close_up.gfx.lz", "background.tt",
        "close_up/palette.pal", [7, 8, 9, 10, 11, 12], 30, 20, 1, 2,
        pal_offset=7, tile_offset=128, dedup_interior=True, max_cb_tiles=768,
        protected_global_range=(458, 636),
    )
    pack_multibank_4bpp(
        "space_background_256x192.png", "intro", "space_background.gfx.lz", "space_background.tt",
        "intro/text_and_ship.pal", [5], 30, 20, 1, 2, dedup_interior=True,
    )
    pack_multibank_4bpp(
        "samus_in_her_ship_256x192.png", "intro", "samus_in_her_ship.gfx.lz", "samus_in_her_ship.tt",
        "intro/samus_in_her_ship.pal", [0, 1, 2, 3, 4], 30, 20, 1, 2,
    )
    pack_multibank_4bpp(
        "view_of_zebes_256x192.png", "intro", "view_of_zebes.gfx.lz", "view_of_zebes.tt",
        "intro/view_of_zebes.pal", [5, 6, 7, 8, 9], 32, 20, 0, 2,
    )
    pack_multibank_4bpp(
        "mother_brain_256x256.png", "intro", "mother_brain.gfx.lz", "mother_brain.tt",
        "intro/mother_brain.pal", [0, 1, 2, 3, 4], 30, 32, 1, 0, dedup_interior=True,
    )


if __name__ == "__main__":
    main()
