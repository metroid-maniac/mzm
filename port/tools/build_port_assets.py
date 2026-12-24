#!/usr/bin/env python3
"""
Master clean-build generator for all NDS & Dual-Mode 256x192 port asset overrides.

Requires base ROM assets already extracted via `python3 tools/extractor.py -r eu`
(populating data/, sound/direct_sound_samples/, and include/extracted/).

Generates all ROM-derived port asset includes strictly inside:
  - port/include/nds_*_data.inc
  - port/include/extracted/data/**
using only the extracted base ROM data, sanitized border-only PNGs
(port/assets/viewport_256x192/**/*_borders.png), and declarative room patches
(port/tools/room_patches/*.json), without mutating any git-tracked files.
"""

import sys
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
ROOT = TOOLS_DIR.parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(TOOLS_DIR))

import apply_room_patches
import audit_budgets as ab
import extend_bg3
import extend_chozodia_hatches
import extend_menus
import extend_save_platform_gfx
import extend_tilesets_14_77
import extend_tourian_broken_hatch
import pack_cutscenes_pngs
import pack_intro_pngs
import pack_menu_pngs
import pack_mode3_bitmaps
import pack_outpainted_menus
import pack_remaining_4bpp
import pack_tourian_escape


def main() -> None:
    print("=== [1/11] Save platform sprite sheets ===")
    extend_save_platform_gfx.main()

    print("=== [2/11] Base menu tilemaps & Title Screen 4bpp margins ===")
    extend_menus.main()
    pack_outpainted_menus.pack_title_screen()

    print("=== [3/11] Menu PNGs & Title Mode 3 bitmap ===")
    pack_menu_pngs.main()

    print("=== [4/11] Mode 3 8bpp margin strips (Credits / Ending / Fusion Gallery) ===")
    pack_mode3_bitmaps.main()

    print("=== [5/11] Intro & Game Start 4bpp backgrounds ===")
    pack_intro_pngs.main()

    print("=== [6/11] In-game cutscenes ===")
    pack_cutscenes_pngs.main()

    print("=== [7/11] Chozodia Escape, Game Over, & Ending posing backgrounds ===")
    pack_remaining_4bpp.main()

    print("=== [8/11] Tourian Escape backgrounds & fireball OAM ===")
    pack_tourian_escape.main()

    print("=== [9/11] Extended tilesets (TS 14, 35, 52, 66, 69, 74, 77) ===")
    loader = ab.AssetLoader()
    for ts in (52, 74, 66):
        extend_chozodia_hatches.expand_tileset(loader, ts)
    extend_tourian_broken_hatch.extend_tileset(loader, 35, include_mb_tank_base=False)
    extend_tourian_broken_hatch.extend_tileset(loader, 69, include_mb_tank_base=True)
    extend_tilesets_14_77.main()

    print("=== [10/11] Gameplay BG3 tilemaps ===")
    extend_bg3.main()

    print("=== [11/11] Declarative per-room BG0/BG1/BG2 patches ===")
    mods = apply_room_patches.apply_patches()
    print(f"=== All NDS/Dual port assets generated cleanly ({len(mods)} patched rooms) ===")


if __name__ == "__main__":
    main()
