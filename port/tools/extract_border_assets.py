#!/usr/bin/env python3
"""
Extract border-only RGBA PNGs (*_borders.png) from all 66 expanded viewport PNGs.

Every pixel inside the original GBA artwork rectangle [pad_t:pad_t+orig_h, pad_l:pad_l+orig_w]
is strictly zeroed to (0, 0, 0, 0) so ZERO original copyrighted GBA pixels are stored
in the border-only PNGs committed to git.
"""

import json
import os
import re
import sys
import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
AUDIT_JSON = os.path.join(ROOT, "port/assets/viewport_256x192/expansion_audit.json")


def to_border_name(canvas_path: str) -> str:
    # e.g. foo_256x192.png -> foo_borders.png
    d, b = os.path.split(canvas_path)
    b2 = re.sub(r"_\d+x\d+\.png$", "_borders.png", b)
    assert b2 != b, f"Unexpected filename: {canvas_path}"
    return os.path.join(d, b2)


def make_border_png(canvas_path: str, tw: int, th: int, pl: int, pt: int, ow: int, oh: int):
    img = Image.open(canvas_path).convert("RGB")
    assert img.size == (tw, th), f"{canvas_path}: {img.size} != {(tw, th)}"
    rgb = np.array(img, dtype=np.uint8)
    rgba = np.zeros((th, tw, 4), dtype=np.uint8)
    rgba[:, :, :3] = rgb
    rgba[:, :, 3] = 255
    # Strictly zero out the entire original GBA center rectangle
    rgba[pt : pt + oh, pl : pl + ow, :] = 0
    out_path = to_border_name(canvas_path)
    Image.fromarray(rgba, "RGBA").save(out_path)
    return out_path


def main():
    audit = json.load(open(AUDIT_JSON))
    count = 0
    for x in audit:
        tw, th = x["target_size"]
        ow, oh = x["orig_size"]
        pl, pr, pt, pb = x["padding"]
        make_border_png(os.path.join(ROOT, x["canvas_file"]), tw, th, pl, pt, ow, oh)
        count += 1

    # Also process the initial 3 menu assets
    initial_3 = [
        ("port/assets/viewport_256x192/chozo_hint_mural_256x192.png", 256, 192, 8, 16, 240, 160),
        ("port/assets/viewport_256x192/file_select_chozo_256x192.png", 256, 192, 8, 16, 240, 160),
        ("port/assets/viewport_256x192/title_screen_bg3_256x392.png", 256, 392, 8, 16, 240, 360),
    ]
    for rel, tw, th, pl, pt, ow, oh in initial_3:
        make_border_png(os.path.join(ROOT, rel), tw, th, pl, pt, ow, oh)
        count += 1

    print(f"Generated {count} border-only *_borders.png files with zeroed centers.")


if __name__ == "__main__":
    main()
