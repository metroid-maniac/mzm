#!/usr/bin/env python3
"""
Pack the 10 single-tiletable 4bpp assets from escapes/, menus/ (game_over_bg),
and ending_cutscene/ into upstream/mzm/include/extracted/data/.
"""

import json
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, ROOT)
from port.tools.pack_cutscenes_pngs import pack_cutscene_4bpp, AUDIT_JSON
import port.tools.pack_cutscenes_pngs as pc

OVERRIDES = {
    "chozodia_escape_samus_in_blue_ship_256x192.png": dict(max_cb_tiles=832),
    "chozodia_escape_crater_bg_256x192.png": dict(max_cb_tiles=832),
    "tourian_escape_samus_in_ship_suit_256x192.png": dict(
        max_cb_tiles=1024,
        mirror_margin_tts=[
            "samus_samus_in_her_ship_looking_left.tt",
            "samus_samus_in_her_ship_looking_right.tt",
        ],
    ),
    "tourian_escape_samus_in_ship_suitless_256x192.png": dict(
        max_cb_tiles=1024,
        mirror_margin_tts=["samus_in_her_ship_suitless.tt"],
    ),
    "tourian_escape_samus_surrounded_256x192.png": dict(max_cb_tiles=1024),
    "tourian_escape_samus_looking_at_mothership_256x192.png": dict(max_cb_tiles=1024),
    "game_over_bg_256x192.png": dict(
        max_cb_tiles=1024, protect_tts=["text.tt", "454520.tt"],
    ),
    "credits_chozo_wall_bottom_zoomed_256x192.png": dict(max_cb_tiles=832),
    "credits_chozo_drawing_256x192.png": dict(max_cb_tiles=832),
    "samus_posing_space_bg_256x192.png": dict(tile_offset=384, max_cb_tiles=1024),
}


def main():
    audit = json.load(open(AUDIT_JSON))
    items = [
        x for x in audit
        if x["category"] in ("escapes", "menus", "ending_cutscene") and "+" not in x["tt"]
    ]
    print(f"=== Packing {len(items)} 4bpp assets (escapes + game_over_bg + ending_cutscene) ===")
    for x in items:
        png_name = os.path.basename(x["canvas_file"])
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


if __name__ == "__main__":
    main()
