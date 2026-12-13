#!/usr/bin/env python3
"""
Pack margin-only 8bpp strips (top 256x16 + bot 256x16 + left 8xorigH + right 8xorigH)
for Mode 3 8bpp screens whose 240xorigH centers are already in GBA ROM.
This reduces ROM overhead by ~9x (~128 KB total instead of ~1.16 MB), keeping
mzm_dual.gba within its original 8 MB ROM size.
"""

import json
import os
import sys
import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, ROOT)
from port.tools.pack_menu_pngs import compress_lz77, decompress_lz77, write_u32_inc
from port.tools.export_expansion_canvases import load_pal

AUDIT_JSON = os.path.join(ROOT, "port/assets/viewport_256x192/expansion_audit.json")
OUT_DIR = os.path.join(ROOT, "port/include")


def pack_8bpp_margins(png_path: str, pal_rel: str, inc_name: str, expected_w: int, expected_h: int):
    import re
    border_path = re.sub(r"_\d+x\d+\.png$", "_borders.png", png_path)
    src_path = border_path if os.path.exists(border_path) else png_path
    img = Image.open(src_path).convert("RGB")
    assert img.size == (expected_w, expected_h), f"{png_path}: {img.size} != {(expected_w, expected_h)}"
    arr_u8 = np.array(img, dtype=np.uint8)
    arr_f = arr_u8.astype(np.float32)

    pal256 = np.array([c[:3] for c in load_pal(pal_rel, 0)], dtype=np.float32)
    rgb_to_idx = {}
    for idx in range(256):
        k = (int(pal256[idx, 0]), int(pal256[idx, 1]), int(pal256[idx, 2]))
        if k not in rgb_to_idx:
            rgb_to_idx[k] = idx

    out_idx = np.zeros((expected_h, expected_w), dtype=np.uint8)
    miss = 0
    for y in range(expected_h):
        for x in range(expected_w):
            if 16 <= y < expected_h - 16 and 8 <= x < 248:
                continue
            k = (int(arr_u8[y, x, 0]), int(arr_u8[y, x, 1]), int(arr_u8[y, x, 2]))
            idx = rgb_to_idx.get(k)
            if idx is None:
                miss += 1
                diff = pal256 - arr_f[y, x]
                dists = 2.0 * diff[:, 0] ** 2 + 4.0 * diff[:, 1] ** 2 + 3.0 * diff[:, 2] ** 2
                idx = int(np.argmin(dists))
            out_idx[y, x] = idx

    top = out_idx[:16, :].tobytes()
    bot = out_idx[expected_h - 16 :, :].tobytes()
    left = out_idx[16 : expected_h - 16, :8].tobytes()
    right = out_idx[16 : expected_h - 16, 248:256].tobytes()
    raw = top + bot + left + right
    comp = compress_lz77(raw)
    assert decompress_lz77(comp) == raw
    n_u32 = write_u32_inc(os.path.join(OUT_DIR, inc_name), comp)
    print(f"  Packed {os.path.basename(png_path):38s} -> {inc_name:34s} ({n_u32:4d} u32s, {len(comp):5d} bytes, miss={miss})")


def main():
    audit = {os.path.basename(x["canvas_file"]): x for x in json.load(open(AUDIT_JSON))}
    print("=== Packing Margin-Only Mode 3 8bpp Strips ===")

    x_wall = audit["credits_chozo_wall_full_256x416.png"]
    pack_8bpp_margins(
        os.path.join(ROOT, x_wall["canvas_file"]),
        x_wall["pal"],
        "nds_credits_wall_data.inc",
        256, 416,
    )

    for i in range(8):
        x = audit[f"ending_image_{i}_256x448.png"]
        pack_8bpp_margins(
            os.path.join(ROOT, x["canvas_file"]),
            x["pal"],
            f"nds_ending_image_{i}_data.inc",
            256, 448,
        )

    for i in range(13):
        x = audit[f"fusion_image_{i}_256x448.png"]
        pack_8bpp_margins(
            os.path.join(ROOT, x["canvas_file"]),
            x["pal"],
            f"nds_fusion_image_{i}_data.inc",
            256, 448,
        )


if __name__ == "__main__":
    main()
