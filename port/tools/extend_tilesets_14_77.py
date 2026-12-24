#!/usr/bin/env python3
"""
Generate in-situ custom 256x192 border tiles and unused-slot metatiles for:
  - sTileset_14 (+4 8x8 tiles -> unused MT 0x131 for Norfair rocky corner/floor transition)
  - sTileset_77 (+29 8x8 tiles -> unused MTs 0x064..0x06D for Chozodia Mothership hatch/pipe extensions)

Writes NDS/Dual overrides to port/include/extracted/data/tilesets/{14,77}.{gfx.lz,tm}.inc.
"""

import struct
import sys
from pathlib import Path
from typing import Dict, List, Tuple

sys.path.insert(0, str(Path(__file__).resolve().parent))
import audit_budgets as ab
import extend_chozodia_hatches as ech
import review_gallery as rg

ROOT = ab.ROOT

TS14_NEW_TILES: List[List[str]] = [
    ["11117777", "11116666", "11116555", "11116555", "11115444", "11111544", "17711111", "17711111"],
    ["11111111", "71111111", "61111111", "61111711", "57117111", "45778181", "11199991", "1AAAAAB1"],
    ["16671111", "15567711", "15556677", "15445566", "74334445", "74334445", "6543345C", "11111111"],
    ["AB899881", "B89AA99B", "899AA99B", "99999991", "9999999B", "AAAAAAAC", "CCCCCCC1", "11111111"],
]

TS14_MT_UPDATES: Dict[int, Tuple[int, int, int, int]] = {
    0x131: (0x527F, 0x5280, 0x5281, 0x5282),
}

TS77_NEW_TILES: List[List[str]] = [
    ["11111111", "11111111", "11111111", "66666666", "55555555", "55555555", "55111111", "57EDDDDD"],
    ["11111111", "11111111", "11111111", "66666666", "55555555", "55555555", "11155555", "DDE75511"],
    ["57777777", "55444444", "55111111", "55444444", "55555555", "55555555", "66666666", "FFFFFFFF"],
    ["77775544", "44455555", "11155555", "44455555", "55555555", "55555555", "66666666", "FFFFFFFF"],
    ["11111111", "11111111", "11111111", "66666666", "55555555", "55555555", "55555555", "55555555"],
    ["55555555", "55555555", "55555555", "55555555", "55555555", "55555555", "66666666", "FFFFFFFF"],
    ["11111111", "11111111", "11111111", "11111111", "11111111", "FFFFFFFF", "22222222", "44444444"],
    ["11111111", "11111111", "11111111", "11111111", "11111111", "FFFFFFFF", "22222322", "44444444"],
    ["44444444", "33333333", "11111111", "34444444", "44444444", "44445444", "33334333", "11111111"],
    ["44444444", "33333333", "11177777", "451EDDDD", "44511111", "44444444", "33333333", "11111111"],
    ["11111111", "11111111", "11111111", "11111111", "11111111", "FFFFFFFF", "22222226", "44444447"],
    ["44444444", "33333333", "77777771", "DDEEF115", "11111154", "44444444", "33333333", "11111111"],
    ["54444447", "43333336", "11111111", "44444447", "44444447", "44444447", "33333336", "11111111"],
    ["11111111", "1BB1BB1B", "1AA1AA1A", "19919919", "B88B88B8", "19919919", "1AA1AA1A", "1AA1AA11"],
    ["11111111", "B1AABBBB", "A199AAB9", "918899A1", "8B889999", "91889999", "A199AAAA", "9199A111"],
    ["1AA1AA1A", "1BA1AA1A", "1BA1AA1A", "1AA1AA1A", "1AA1AA1A", "1AA1AA1A", "1BB1BB1B", "11111111"],
    ["A199A19A", "A1A9A1AB", "A119A1AA", "A199A1AA", "A199A111", "A199AAAA", "B1AABBBB", "11111111"],
    ["11111111", "BBBB111B", "AAAABB1B", "9999AA1A", "9999AAB9", "9999AA1A", "AAAABB1B", "111ABB1B"],
    ["11111111", "B1BB1BB1", "A1AA1AA1", "91991991", "8B88B88B", "91991991", "A1AA1AA1", "A1AA1AA1"],
    ["991AB11B", "AA1AB11B", "AA1ABB1B", "AA1ABB1B", "111ABB1B", "AAAABB1B", "BBBB111B", "11111111"],
    ["A1AA1BA1", "A1AB11A1", "A1AB1AA1", "A1AA1AA1", "A1AA1AA1", "A1AA1AA1", "B1BB1BB1", "11111111"],
    ["11111111", "1ABBBBBB", "19AAAAAA", "1899999B", "B8888889", "18999999", "19AA1119", "19AA1A19"],
    ["11111111", "B111BB1B", "AB11AA1A", "9A119919", "89BB88B8", "9A119919", "AB11AA1A", "AB11BB1B"],
    ["19A11A19", "19AB1A19", "19AA1A19", "19AA1A19", "19AA1119", "19AAAAAA", "1ABBBBBB", "11111111"],
    ["AB111111", "AB11BB1B", "AB11AA1A", "AB119919", "AB1199B9", "AB11AA1A", "B111BB1B", "11111111"],
    ["11111111", "B1BB1BB1", "A1AA1AA1", "91991991", "8B88B88B", "91991991", "A1AA1AA1", "B1BB1BB1"],
    ["11111111", "ABBBBBBB", "9AAAAAAA", "899B9999", "88888888", "89999999", "9AA1119A", "9AA1A19A"],
    ["11111111", "B1BB1BB1", "A1AA1AA1", "91991991", "9B99B991", "A1AA1AA1", "B1BB1BB1", "11111111"],
    ["ABA1A19A", "1BA1A19A", "9AA1A19A", "9AA1A19A", "9AA1119A", "9AAAAAAA", "ABBBBBBB", "11111111"],
]

TS77_MT_UPDATES: Dict[int, Tuple[int, int, int, int]] = {
    0x064: (0xF15E, 0xF15E, 0xF15F, 0xF15F),
    0x065: (0xF15A, 0xF15B, 0xF15C, 0xF15D),
    0x066: (0xF160, 0xF161, 0xF162, 0xF163),
    0x067: (0xF160, 0xF164, 0xF165, 0xF166),
    0x068: (0xF167, 0xF168, 0xF169, 0xF16A),
    0x069: (0xF16B, 0xF16C, 0xF16D, 0xF16E),
    0x06A: (0xF16F, 0xF170, 0xF171, 0xF172),
    0x06B: (0xF173, 0xF174, 0xF175, 0xF176),
    0x06C: (0xF962, 0xF963, 0xF960, 0xF961),
    0x06D: (0xF965, 0xF966, 0xF960, 0xF964),
}


def build_tileset_override(
    loader: ab.AssetLoader,
    ts_num: int,
    new_tiles_rows: List[List[str]],
    mt_updates: Dict[int, Tuple[int, int, int, int]],
) -> None:
    gfx_sym = f"sTileset_{ts_num}_Gfx"
    tm_sym = f"sTileset_{ts_num}_Tilemap"

    gfx_orig_lz, _ = loader.load_bytes(gfx_sym, nds=False)
    gfx_orig = rg.decompress_lz77(gfx_orig_lz)
    assert len(gfx_orig) % 32 == 0

    new_tiles_bytes = b"".join(ech.encode_4bpp_tile(rows) for rows in new_tiles_rows)
    gfx_new = gfx_orig + new_tiles_bytes
    assert 0x5800 + len(gfx_new) <= 0xC000, f"TS {ts_num} exceeds BG1/2 VRAM cap!"

    gfx_new_lz = ech.compress_lz77(gfx_new)
    assert rg.decompress_lz77(gfx_new_lz) == gfx_new, f"LZ77 roundtrip failed for TS {ts_num}"

    tm_orig, _ = loader.load_bytes(tm_sym, nds=False)
    tm_new = bytearray(tm_orig)
    for mt_idx, quad in mt_updates.items():
        off = 2 + mt_idx * 8
        orig_quad = struct.unpack("<4H", tm_orig[off : off + 8])
        assert orig_quad == (0x0040, 0x0040, 0x0040, 0x0040), (
            f"TS {ts_num} MT 0x{mt_idx:03X} expected unused (0x0040*4), got {orig_quad}"
        )
        tm_new[off : off + 8] = struct.pack("<4H", *quad)

    _, gfx_rel, _ = loader.syms[gfx_sym]
    _, tm_rel, _ = loader.syms[tm_sym]
    ech.write_u32_inc(ROOT / "port/include/extracted" / gfx_rel, gfx_new_lz)
    ech.write_u8_inc(ROOT / "port/include/extracted" / tm_rel, bytes(tm_new))
    print(
        f"Expanded TS {ts_num}: +{len(new_tiles_rows)} tiles "
        f"(LZ {len(gfx_orig_lz)} -> {len(gfx_new_lz)} bytes), "
        f"populated {len(mt_updates)} unused metatile(s)"
    )


def main() -> None:
    loader = ab.AssetLoader()
    build_tileset_override(loader, 14, TS14_NEW_TILES, TS14_MT_UPDATES)
    build_tileset_override(loader, 77, TS77_NEW_TILES, TS77_MT_UPDATES)


if __name__ == "__main__":
    main()
