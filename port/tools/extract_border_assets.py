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
        cpath = os.path.join(ROOT, x["canvas_file"])
        if os.path.basename(cpath) == "enter_tourian_bg_256x192.png":
            # Original 31x20 visible region is shifted by pad_l=8, pad_t=16, with (0,0) tile repainted
            img = Image.open(cpath).convert("RGB")
            rgb = np.array(img, dtype=np.uint8)
            rgba = np.zeros((th, tw, 4), dtype=np.uint8)
            rgba[:, :, :3] = rgb
            rgba[:, :, 3] = 255
            rgba[16:176, 8:256, :] = 0
            rgba[16:24, 8:16, :3] = rgb[16:24, 8:16]
            rgba[16:24, 8:16, 3] = 255
            Image.fromarray(rgba, "RGBA").save(to_border_name(cpath))
        else:
            make_border_png(cpath, tw, th, pl, pt, ow, oh)
        count += 1

    # Also process the initial 3 menu assets
    initial_3 = [
        ("port/assets/viewport_256x192/chozo_hint_mural_256x192.png", 256, 192, 8, 16, 240, 160),
        ("port/assets/viewport_256x192/file_select_chozo_256x192.png", 256, 192, 8, 16, 240, 160),
        ("port/assets/viewport_256x192/title_screen_bg3_256x392.png", 256, 392, 8, 16, 240, 360),
    ]
    for rel, tw, th, pl, pt, ow, oh in initial_3:
        p = os.path.join(ROOT, rel)
        if os.path.exists(p):
            make_border_png(p, tw, th, pl, pt, ow, oh)
            count += 1

    # Additional expanded Tourian Escape / Chozodia Escape / Cutscene canvases
    extra_canvases = [
        ("port/assets/viewport_256x192/cutscenes/before_ruins_test_samus_close_up_eyes_closed_256x192.png", 256, 192, 8, 16, 240, 160, False),
        ("port/assets/viewport_256x192/cutscenes/before_ruins_test_samus_close_up_outline_256x192.png", 256, 192, 8, 16, 240, 160, False),
        ("port/assets/viewport_256x192/cutscenes/before_ruins_test_young_samus_and_grey_voice_256x64.png", 256, 64, 8, 0, 240, 64, False),
        ("port/assets/viewport_256x192/cutscenes/before_ruins_test_young_samus_and_grey_voice_close_up_336x192.png", 336, 192, 8, 16, 320, 160, False),
        ("port/assets/viewport_256x192/escapes/chozodia_escape_mother_ship_flash_256x192.png", 256, 192, 8, 16, 240, 160, False),
        ("port/assets/viewport_256x192/escapes/chozodia_escape_zebes_bg_288x192.png", 288, 192, 16, 16, 256, 160, False),
        ("port/assets/viewport_256x192/escapes/tourian_escape_zebes_288x192.png", 288, 192, 8, 16, 240, 160, False),
        ("port/assets/viewport_256x192/escapes/tourian_escape_samus_looking_256x192.png", 256, 192, 8, 16, 240, 160, False),
        ("port/assets/viewport_256x192/escapes/tourian_escape_samus_getting_shot_256x192.png", 256, 192, 8, 16, 240, 160, False),
        ("port/assets/viewport_256x192/escapes/tourian_escape_fireball_256x192.png", 256, 192, 8, 16, 240, 160, True),
        ("port/assets/viewport_256x192/escapes/tourian_escape_crash_fg_256x192.png", 256, 192, 8, 16, 240, 160, False),
        ("port/assets/viewport_256x192/escapes/tourian_escape_sky_bg_256x352.png", 256, 352, 8, 16, 240, 256, False),
        ("port/assets/viewport_256x192/escapes/tourian_escape_sky_fg_256x352.png", 256, 352, 8, 16, 240, 320, False),
        ("port/assets/viewport_256x192/escapes/tourian_escape_mothership_fg_288x192.png", 288, 192, 16, 16, 240, 160, False),
        ("port/assets/viewport_256x192/escapes/tourian_escape_mothership_bg_288x192.png", 288, 192, 16, 16, 240, 160, False),
    ]
    for rel, tw, th, pl, pt, ow, oh, keep_alpha in extra_canvases:
        p = os.path.join(ROOT, rel)
        if not os.path.exists(p):
            continue
        if keep_alpha:
            rgba = np.array(Image.open(p).convert("RGBA"), dtype=np.uint8)
            assert rgba.shape[:2] == (th, tw)
            rgba[rgba[:, :, 3] == 0] = 0
            rgba[pt : pt + oh, pl : pl + ow, :] = 0
            Image.fromarray(rgba, "RGBA").save(to_border_name(p))
        else:
            make_border_png(p, tw, th, pl, pt, ow, oh)
        count += 1

    # Ensure tourian_escape_crash_exp_borders.png zeroes all original GBA pixels while preserving seam touchups
    exp_canvas = os.path.join(ROOT, "port/assets/viewport_256x192/escapes/tourian_escape_crash_exp_256x192.png")
    exp_orig = os.path.join(ROOT, "port/assets/viewport_256x192/escapes/tourian_escape_crash_exp_orig_240x160.png")
    if os.path.exists(exp_canvas) and os.path.exists(exp_orig):
        c_exp = np.array(Image.open(exp_canvas).convert("RGB"), dtype=np.uint8)
        o_exp = np.array(Image.open(exp_orig).convert("RGB"), dtype=np.uint8)
        rgba_exp = np.zeros((192, 256, 4), dtype=np.uint8)
        rgba_exp[:, :, :3] = c_exp
        rgba_exp[:, :, 3] = 255
        same_as_orig = np.all(c_exp[16:176, 8:248] == o_exp, axis=2)
        rgba_exp[16:176, 8:248][same_as_orig] = 0
        Image.fromarray(rgba_exp, "RGBA").save(to_border_name(exp_canvas))
        count += 1

    # Ensure ridley_spawn_samus_borders.png always has rows 0..127 zeroed
    rs_border = os.path.join(ROOT, "port/assets/viewport_256x192/cutscenes/ridley_spawn_samus_borders.png")
    if os.path.exists(rs_border):
        rs_rgba = np.array(Image.open(rs_border).convert("RGBA"), dtype=np.uint8)
        rs_rgba[:128, :, :] = 0
        Image.fromarray(rs_rgba, "RGBA").save(rs_border)

    print(f"Generated {count} border-only *_borders.png files with zeroed centers.")


if __name__ == "__main__":
    main()
