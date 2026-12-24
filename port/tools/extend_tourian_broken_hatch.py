#!/usr/bin/env python3
"""
Generate ruined/broken Tourian hatch continuation tiles in situ for
sTileset_35 (used by tourian_8 and tourian_10) and sTileset_69 (used by
tourian_9), appending 32 new 8x8 tiles (8 new 16x16 metatiles) using
Palette Bank 6 (indices 1..6), and patch tourian_8, tourian_9, and
tourian_10 in port/tools/room_patches/tourian.json.
"""

import json
import struct
import sys
from pathlib import Path
from typing import List

sys.path.insert(0, str(Path(__file__).resolve().parent))
import audit_budgets as ab
import extend_chozodia_hatches as ech
import review_gallery as rg

ROOT = ab.ROOT

# 8 x (16x16) ruined/broken Tourian copper hatch continuation metatiles:
#   +0..+3 (0x0230..0x0233): Right-side continuation for tourian_8 (continues 0x0118..0x0148)
#   +4..+7 (0x0234..0x0237): Left-side continuation for tourian_10 (continues 0x0115..0x0145)
# Built directly from the intact hatch's exact horizontal rail heights and cylindrical
# horizontal-band shading (6/5 top & bottom -> 4 mid -> 3/2 centerline, dimmed/rusted by blast damage).
# Palette Bank 6: 1=deep navy, 2=bright peach, 3=light copper, 4=mid copper, 5=dark rust, 6=burnt rust outline
BROKEN_HATCH_MTS: List[List[str]] = [
    # MT +0 (0x0230): Right-side top ruined rails (continues 0x0118 rightward)
    [
        "1111111111111111",
        "1111111111111111",
        "1111111111111111",
        "1111111111665561",
        "1111116655555555",
        "1111111111111111",
        "1111111111111111",
        "5611111111111111",
        "1116111511151115",
        "1165444444444444",
        "1655555555665555",
        "1544411111111111",
        "1544561111665561",
        "1545555555555555",
        "1655566555566555",
        "1166611655611655",
    ],
    # MT +1 (0x0231): Right-side upper-mid blasted cylindrical ribs (continues 0x0128 rightward)
    [
        "1111111165445444",
        "1111111111111111",
        "1111111116656665",
        "1111111165445444",
        "1111111165445444",
        "1111111654445444",
        "5561111654445444",
        "1161116543344334",
        "1111116543344334",
        "6111116543344334",
        "6111165433344334",
        "6111165432233223",
        "6111165432233223",
        "1111654322233223",
        "4461654322233223",
        "4456543322233223",
    ],
    # MT +2 (0x0232): Right-side lower-mid blasted cylindrical ribs (continues 0x0138 rightward)
    [
        "6445643322233223",
        "5445643222233223",
        "5561164322233223",
        "1111165432233223",
        "1111116543344334",
        "1111116543344334",
        "5611111654344334",
        "4561111654445444",
        "5611111654445444",
        "6111111165445444",
        "5611111165445444",
        "6111111116656665",
        "1111111111111111",
        "1111111165445444",
        "6111111111111111",
        "1111111111111111",
    ],
    # MT +3 (0x0233): Right-side bottom ruined rails (continues 0x0148 rightward)
    [
        "1111111165561165",
        "4611111655566555",
        "6561111555555555",
        "1656111111665561",
        "1165611111111111",
        "5616555555665555",
        "6111654444444444",
        "1111111511151115",
        "1111111111111111",
        "1116111111111111",
        "6445611111111111",
        "6444555555555555",
        "6555566666666661",
        "6666611111111111",
        "6661111111111111",
        "1111111111111111",
    ],
    # MT +4 (0x0234): Left-side top ruined rails (continues 0x0115 leftward)
    [
        "1111111111111111",
        "1111111111111111",
        "1111111111111111",
        "5555555556611116",
        "5555555555566111",
        "1111111111111166",
        "1111111111111111",
        "1511151115111111",
        "4444444444456111",
        "5555665555556111",
        "1111111111111111",
        "1655661111111111",
        "5555555555561111",
        "5556655556656111",
        "5561165561166111",
        "1111111111116666",
    ],
    # MT +5 (0x0235): Left-side upper-mid blasted cylindrical ribs (continues 0x0125 leftward)
    [
        "4445444544456111",
        "1111111111111116",
        "5666566656611111",
        "4445444544561111",
        "4445444544561111",
        "4445444544456111",
        "4445444544456111",
        "4334433443345654",
        "4334433443345644",
        "4334433443344532",
        "4334433443344533",
        "3223322332234533",
        "3223322332234523",
        "3223322332234523",
        "3223322332234424",
        "3223322332234423",
    ],
    # MT +6 (0x0236): Left-side lower-mid blasted cylindrical ribs (continues 0x0135 leftward)
    [
        "3223322332234422",
        "3223322332234422",
        "3223322332234523",
        "3223322332234533",
        "4334433443344543",
        "4334433443345534",
        "4334433443345634",
        "4445444544456543",
        "4445444544456644",
        "4445444544561655",
        "4445444544561111",
        "5666566656611111",
        "1111111111111111",
        "4445444544456111",
        "1111111111111111",
        "1111111111111111",
    ],
    # MT +7 (0x0237): Left-side bottom ruined rails (continues 0x0145 leftward)
    [
        "5561165561161111",
        "5556655556656111",
        "5555555555556111",
        "1655661111111111",
        "1111111111111161",
        "5555665555561151",
        "4444444444561141",
        "1511151115111151",
        "1111111111111151",
        "1111111111111161",
        "1111111111111161",
        "5555555555561111",
        "6666666666561161",
        "1111111111111111",
        "1111111111111111",
        "1111111111111111",
    ],
]

# 8 x (16x16) Mother Brain tank pedestal continuation metatiles for tourian_9
# (TS 69 only, placed at x=4..11, y=22 directly below 0x0120..0x0127).
# Uses Palette Bank 5:
#   1=deep navy, 6=rose, 7=plum, 8=dark plum (mechanical ribs)
#   9=bright gold, A=amber, B=bronze, C=deep rust, D=dark brown, F=crimson outline (pillars)
# Half-tile edge metatiles (x=4 left half = Bank 4 wall, x=11 right half = Bank 3 void)
# reuse existing tiles for their outer 8px columns and only encode the Bank 5 inner 8px.
MB_TANK_BASE_COL4_RIGHT: List[str] = [
    # Continues 0x0120 BR (row 7: FBA9AABB)
    "FBA9AABB",
    "FBA9AABB",
    "FCA9ABCB",
    "FDABABCB",
    "FBCCCCAD",
    "FBDDDDAD",
    "FBA9AABB",
    "FBA9AABB",
    "FBA9AABB",
    "FCA9ABCB",
    "FCA9ABCB",
    "FDABABCB",
    "FBCCCCAD",
    "FBDDDDAD",
    "FBA9AABB",
    "FBA9ABBB",
]

MB_TANK_BASE_COL11_LEFT: List[str] = [
    # Continues 0x0127 BL (row 7: CBABCCDF)
    "CBABCCDF",
    "CBABCCDF",
    "CBABCCDF",
    "CBABCCDF",
    "CCBBCCDF",
    "CDDDCCDF",
    "CBABCCDF",
    "CBABCCDF",
    "CBABCCDF",
    "CBABCCDF",
    "CCBBCCDF",
    "CDDDCCDF",
    "CBABCCDF",
    "CBABCCDF",
    "CBABCCDF",
    "CCBBCCDF",
]

MB_TANK_BASE_FULL_MTS: List[List[str]] = [
    # x=5 (continues 0x0121 row 7: BC11DCC1 | C1111111)
    [
        "BC11DCC1C1111111",
        "BC11DCB111111111",
        "BC11DBB111118888",
        "BD11DBB111187777",
        "DD11DCC111186666",
        "DD11DDC111188888",
        "BC11DCC111111111",
        "BC11DBB111111111",
        "BC11DBB111118888",
        "BC11DCB111187777",
        "BD11DCC111187777",
        "DD11DDC111188888",
        "DD11DCC111111111",
        "BC11DBB111111111",
        "BC11DBB111118888",
        "BC11DCC111187777",
    ],
    # x=6 (continues 0x0122 row 7: 111DBA99 | AABBBC11)
    [
        "111DBA99AABBBC11",
        "111DBA99AABBBC11",
        "881DBA99AABBBC11",
        "771DBA99AABBBC11",
        "661DCA99ABBBCC11",
        "881DDDAAABCCDD11",
        "111DBA99AABBBC11",
        "111DBA99AABBBC11",
        "881DBA99AABBBC11",
        "771DBA99AABBBC11",
        "771DCA99ABBBCC11",
        "881DDDAAABCCDD11",
        "111DBA99AABBBC11",
        "111DBA99AABBBC11",
        "881DBA99AABBBC11",
        "771DBA99AABBBC11",
    ],
    # x=7 (continues 0x0123 row 7: 11181111 | 11111111)
    [
        "1118111111111111",
        "1118877788887666",
        "1118188811118777",
        "1118111111111888",
        "1118111177111111",
        "1118877788776666",
        "1118188811887777",
        "1118111111118888",
        "1118111111111111",
        "1118877788887666",
        "1118188811118777",
        "1118111111111888",
        "1118111177111111",
        "1118877788776666",
        "1118188811887777",
        "1118111111118888",
    ],
    # x=8 (continues 0x0124 row 7: 11118888 | 81111111)
    [
        "1111888881111111",
        "677765557888111D",
        "788877778111111D",
        "888888888111111D",
        "111188888111111D",
        "666611111111111D",
        "777765557888811D",
        "8888777781118888",
        "1111888881111111",
        "677765557888111D",
        "788877778111111D",
        "888888888111111D",
        "111188888111111D",
        "666611111111111D",
        "777765557888811D",
        "8888777781118888",
    ],
    # x=9 (continues 0x0125 row 7: DDCCDCAA | B9ABD111)
    [
        "DDCCDCAA" + "B9ABD111",
        "DDCCDCAA" + "B9ABD111",
        "DDCCBCAA" + "B9ABD666",
        "DDCCBCAA" + "B9ABD777",
        "DDCCBCAA" + "B9ABD888",
        "DDDDDCBB" + "CBBCD111",
        "DDCCBCAA" + "B9ABD111",
        "DDCCBCAA" + "B9ABD111",
        "DDCCBCAA" + "B9ABD666",
        "DDCCBCAA" + "B9ABD777",
        "DDCCBCAA" + "B9ABD888",
        "DDDDDCBB" + "CBBCD111",
        "DDCCBCAA" + "B9ABD111",
        "DDCCBCAA" + "B9ABD111",
        "DDCCBCAA" + "B9ABD666",
        "DDCCBCAA" + "B9ABD777",
    ],
    # x=10 (continues 0x0126 row 7: 11111111 | 11111DDC)
    [
        "1111111111111DDC",
        "1111111111111DDC",
        "6661778881111DDC",
        "7777881118888DDC",
        "8888111111111DDC",
        "1111111111111DDD",
        "1111111111111DDC",
        "1111111111111DDC",
        "6661778881111DDC",
        "7777881118888DDC",
        "8888111111111DDC",
        "1111111111111DDD",
        "1111111111111DDC",
        "1111111111111DDC",
        "6661778881111DDC",
        "7777881118888DDC",
    ],
]


def split_mt_16x16(rows16: List[str]) -> List[bytes]:
    assert len(rows16) == 16 and all(len(r) == 16 for r in rows16)
    tl = ech.encode_4bpp_tile([r[:8] for r in rows16[:8]])
    tr = ech.encode_4bpp_tile([r[8:] for r in rows16[:8]])
    bl = ech.encode_4bpp_tile([r[:8] for r in rows16[8:]])
    br = ech.encode_4bpp_tile([r[8:] for r in rows16[8:]])
    return [tl, tr, bl, br]


def extend_tileset(loader: ab.AssetLoader, ts_id: int, include_mb_tank_base: bool = False) -> int:
    gfx_sym = f"sTileset_{ts_id}_Gfx"
    tm_sym = f"sTileset_{ts_id}_Tilemap"

    gfx_orig_lz, _ = loader.load_bytes(gfx_sym, nds=False)
    gfx_orig = rg.decompress_lz77(gfx_orig_lz)
    assert len(gfx_orig) % 32 == 0
    base_tile_idx = (0x5800 + len(gfx_orig) - 0x4000) // 32

    def ent(tidx: int, bank: int = 6, flip: int = 0) -> int:
        return (bank << 12) | (flip << 10) | (tidx & 0x3FF)

    new_tiles: List[bytes] = []
    new_mts = []

    for mt_rows in BROKEN_HATCH_MTS:
        t = base_tile_idx + len(new_tiles)
        new_tiles.extend(split_mt_16x16(mt_rows))
        new_mts.append((ent(t, 6), ent(t + 1, 6), ent(t + 2, 6), ent(t + 3, 6)))

    if include_mb_tank_base:
        # +8: x=4, y=22 (left 8px reuses Bank 4 wall edge t0D4/t0F0 hflip, right 8px Bank 5 amber pillar)
        t = base_tile_idx + len(new_tiles)
        new_tiles.append(ech.encode_4bpp_tile(MB_TANK_BASE_COL4_RIGHT[:8]))
        new_tiles.append(ech.encode_4bpp_tile(MB_TANK_BASE_COL4_RIGHT[8:]))
        new_mts.append((ent(0x0D4, 4, 1), ent(t, 5), ent(0x0F0, 4, 1), ent(t + 1, 5)))

        # +9..+14: x=5..10, y=22 (full 16x16 Bank 5 tank pedestal)
        for mt_rows in MB_TANK_BASE_FULL_MTS:
            t = base_tile_idx + len(new_tiles)
            new_tiles.extend(split_mt_16x16(mt_rows))
            new_mts.append((ent(t, 5), ent(t + 1, 5), ent(t + 2, 5), ent(t + 3, 5)))

        # +15: x=11, y=22 (left 8px Bank 5 right amber pillar, right 8px Bank 4 vertical wall t0D4/t0F0)
        t = base_tile_idx + len(new_tiles)
        new_tiles.append(ech.encode_4bpp_tile(MB_TANK_BASE_COL11_LEFT[:8]))
        new_tiles.append(ech.encode_4bpp_tile(MB_TANK_BASE_COL11_LEFT[8:]))
        new_mts.append((ent(t, 5), ent(0x0D4, 4, 0), ent(t + 1, 5), ent(0x0F0, 4, 0)))

    gfx_new = gfx_orig + b"".join(new_tiles)
    assert 0x5800 + len(gfx_new) <= 0xC000, f"TS {ts_id} exceeds BG1/2 VRAM cap!"

    gfx_new_lz = ech.compress_lz77(gfx_new)
    assert rg.decompress_lz77(gfx_new_lz) == gfx_new, f"LZ77 roundtrip failed for TS {ts_id}"

    tm_orig, _ = loader.load_bytes(tm_sym, nds=False)
    num_mt = (len(tm_orig) - 2) // 8
    header = tm_orig[:2]
    mt_body = tm_orig[2 : 2 + num_mt * 8]
    tail = tm_orig[2 + num_mt * 8 :]

    tm_new = header + mt_body + b"".join(struct.pack("<4H", *m) for m in new_mts) + tail

    _, gfx_rel, _ = loader.syms[gfx_sym]
    _, tm_rel, _ = loader.syms[tm_sym]
    ech.write_u32_inc(ROOT / "port/include/extracted" / gfx_rel, gfx_new_lz)
    ech.write_u8_inc(ROOT / "port/include/extracted" / tm_rel, tm_new)

    print(
        f"Expanded TS {ts_id}: +{len(new_tiles)} tiles (idx 0x{base_tile_idx:03X}..0x{base_tile_idx+len(new_tiles)-1:03X}, "
        f"LZ {len(gfx_orig_lz)} -> {len(gfx_new_lz)} bytes), "
        f"+{len(new_mts)} metatiles (0x{num_mt:03X}..0x{num_mt+len(new_mts)-1:03X})"
    )
    return num_mt


def main() -> None:
    loader = ab.AssetLoader()
    num_mt_35 = extend_tileset(loader, 35, include_mb_tank_base=False)
    num_mt_69 = extend_tileset(loader, 69, include_mb_tank_base=True)

    # Patch tourian_8 (32, 104..107), tourian_9 (left/right hatches, left edge pins, MB tank base), and tourian_10 (1, 3..8)
    patch_path = ROOT / "port/tools/room_patches/tourian.json"
    data = json.loads(patch_path.read_text())

    coords8 = {(32, 104 + dy) for dy in range(4)}
    ops8 = [o for o in data.setdefault("tourian_8", {"bg1": []})["bg1"] if (o.get("x"), o.get("y")) not in coords8]
    for dy in range(4):
        ops8.append({"x": 32, "y": 104 + dy, "mt": f"0x{num_mt_35 + dy:04X}"})
    data["tourian_8"]["bg1"] = ops8

    # tourian_9:
    # - Left edge pins: (1,7) ceiling, (1,8) tube, (1,9) floor, (1,10..11) decoration, (1,19) decoration
    # - Left broken hatch (1,14..17) + floor (1,18); Right broken hatch (62,14..17) + floor (62,18)
    # - Mother Brain tank base extension: (2,22)..(11,22)
    t9_new = [
        # Left edge pins
        (1, 7, "0x00E8"),
        (1, 8, "0x006A"),
        (1, 9, "0x00DA"),
        (1, 10, "0x00CB"),
        (1, 11, "0x00CA"),
        (1, 19, "0x00CB"),
        # Left broken hatch continuation (x=1, y=14..17) + floor border (x=1, y=18)
        (1, 14, f"0x{num_mt_69 + 4:04X}"),
        (1, 15, f"0x{num_mt_69 + 5:04X}"),
        (1, 16, f"0x{num_mt_69 + 6:04X}"),
        (1, 17, f"0x{num_mt_69 + 7:04X}"),
        (1, 18, "0x010A"),
        # Right broken hatch continuation (x=62, y=14..17) + floor border (x=62, y=18)
        (62, 14, f"0x{num_mt_69 + 0:04X}"),
        (62, 15, f"0x{num_mt_69 + 1:04X}"),
        (62, 16, f"0x{num_mt_69 + 2:04X}"),
        (62, 17, f"0x{num_mt_69 + 3:04X}"),
        (62, 18, "0x00D7"),
        # Mother Brain tank base extension (2,22)..(11,22)
        (2, 22, "0x012A"),
        (3, 22, "0x012B"),
        (4, 22, f"0x{num_mt_69 + 8:04X}"),
        (5, 22, f"0x{num_mt_69 + 9:04X}"),
        (6, 22, f"0x{num_mt_69 + 10:04X}"),
        (7, 22, f"0x{num_mt_69 + 11:04X}"),
        (8, 22, f"0x{num_mt_69 + 12:04X}"),
        (9, 22, f"0x{num_mt_69 + 13:04X}"),
        (10, 22, f"0x{num_mt_69 + 14:04X}"),
        (11, 22, f"0x{num_mt_69 + 15:04X}"),
    ]
    t9_coords = {(x, y) for x, y, _ in t9_new}

    def _is_replaced_t9_op(o: dict) -> bool:
        y = o.get("y")
        xs = {o["x"]} if "x" in o else set(range(o.get("x0", -1), o.get("x1", -1) + 1))
        if any((x, y) in t9_coords for x in xs):
            return True
        if y in (14, 15, 16, 17) and (xs & {0, 63}):
            return True
        return False

    ops9 = [o for o in data.setdefault("tourian_9", {"bg1": []})["bg1"] if not _is_replaced_t9_op(o)]
    for x, y, mt in t9_new:
        ops9.append({"x": x, "y": y, "mt": mt})
    data["tourian_9"]["bg1"] = ops9

    t10_new = [
        (1, 3, "0x0076"),
        (1, 4, f"0x{num_mt_35 + 4:04X}"),
        (1, 5, f"0x{num_mt_35 + 5:04X}"),
        (1, 6, f"0x{num_mt_35 + 6:04X}"),
        (1, 7, f"0x{num_mt_35 + 7:04X}"),
        (1, 8, "0x0087"),
    ]
    coords10 = {(x, y) for x, y, _ in t10_new}
    ops10 = [o for o in data.setdefault("tourian_10", {"bg1": []})["bg1"] if (o.get("x"), o.get("y")) not in coords10]
    for x, y, mt in t10_new:
        ops10.append({"x": x, "y": y, "mt": mt})
    data["tourian_10"]["bg1"] = ops10

    ordered = {k: data[k] for k in sorted(data.keys(), key=lambda s: int(s.split("_")[1]))}
    patch_path.write_text(json.dumps(ordered, indent=2) + "\n")
    print(f"Patched tourian_8 (32, 104..107) -> 0x{num_mt_35:04X}..0x{num_mt_35+3:04X}")
    print(
        f"Patched tourian_9 left (1, 14..18) -> 0x{num_mt_69+4:04X}..0x{num_mt_69+7:04X}, 0x010A; "
        f"right (62, 14..18) -> 0x{num_mt_69:04X}..0x{num_mt_69+3:04X}, 0x00D7"
    )
    print(f"Patched tourian_10 (1, 3..8) -> 0x0076, 0x{num_mt_35+4:04X}..0x{num_mt_35+7:04X}, 0x0087")


if __name__ == "__main__":
    main()
