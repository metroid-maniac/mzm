#!/usr/bin/env python3
"""
Generate Chozo Ruins extended hatch corridor tiles/metatiles in situ for
sTileset_52 (shared by TS 52, 57, 58, 59, 60), sTileset_74, and sTileset_66,
and patch all Chozodia rooms containing Chozo Ruins standing hatches (4-tall)
or Morph Ball hatches (1-tall) into port/tools/room_patches/chozodia.json.

All new tiles use Palette Bank 15 indices 1..7 (identical color ramp across
TS 52/57/58/59/60, TS 74, and TS 66) matching chozodia_36's reference stone
shading (MT 0x0156) and the Chozo doorway arches (0x0CA..0x0FB / 0x0F8..0x0F9).
"""

import hashlib
import json
import struct
import sys
from pathlib import Path
from typing import Dict, List, Tuple

sys.path.insert(0, str(Path(__file__).resolve().parent))
import audit_budgets as ab
import review_gallery as rg

ROOT = ab.ROOT

# 14 new 8x8 4bpp tiles (16px-wide authentic Chozodia carved-stone hatch tunnel,
# Palette Bank 15 indices 1..7) — exact top-down lighting matching 0x0CB..0x0FB
# and 0x0F8..0x0F9 (shadow '5' directly above the 2px '1' center slit, bright '3'
# highlight directly below the slit!), plus rich interlocking Chozodia key-fret
# patterns on top/bottom/mid/morph bands.
# 16px-wide carved-stone bands (top0, top1, morph0, morph1) -> 8 tiles (L/R pairs)
BAND_ART: Dict[str, List[str]] = {
    # Aligns with 0x0CB/0x0CA rows 0..7:
    # Single joined, 1px-wide, junction-free Chozo meander groove (authentic Chozodia line grammar)
    "top0": [
        "1111111111111111",
        "7777777777777777",
        "7111117777111117",
        "7177717777177717",
        "6161616666161616",
        "6111611111161116",
        "6666666666666666",
        "6666666666666666",
    ],
    # Aligns with 0x0CB/0x0CA rows 8..15:
    # Single continuous 1px-wide stepped Chozo groove continuing 0x0CB/0x0CA's y=11 (7777) & y=13 (666666)
    "top1": [
        "5555555555555555",
        "5551111111111555",
        "5557555555557555",
        "7777555555557777",
        "5555555555555555",
        "6666666666666666",
        "5555555555555555",
        "5555555555555555",
    ],
    # Aligns with 0x0F8/0x0F9 rows 0..7 (morph top half):
    # Single joined, 1px-wide, junction-free Chozo meander -> y=6 shadow '5' -> y=7 slit '1'
    "morph0": [
        "1111111111111111",
        "6666666666666666",
        "6111116666111116",
        "6166616666166616",
        "5151515555151515",
        "5111511111151115",
        "5555555555555555",
        "1111111111111111",
    ],
    # Aligns with 0x0F8/0x0F9 rows 8..15 (morph bottom half):
    # y=8 slit '1' -> y=9 clean highlight '4' -> mirrored 1px-wide junction-free Chozo meander
    "morph1": [
        "1111111111111111",
        "4444444444444444",
        "5111511111151115",
        "5151515555151515",
        "6166616666166616",
        "6111116666111116",
        "6666666666666666",
        "1111111111111111",
    ],
}

# 11 modular 8x8 stone tiles for umid/lmid (combined + H-flipped into 6 umid + 6 lmid metatiles = 36 combinations)
STONE_TILES_8X8: Dict[str, List[str]] = {
    # Plain smooth Chozodia stone (usable in umid top row and lmid bottom row)
    "plain_mid": [
        "44444444",
        "44444444",
        "44444444",
        "44444444",
        "44444444",
        "44444444",
        "44444444",
        "44444444",
    ],
    # Subtle 2px top-down lit chip (like MT 0x069)
    "mid_chip_a": [
        "44444444",
        "44444444",
        "44444444",
        "44444444",
        "44455444",
        "44433444",
        "44444444",
        "44444444",
    ],
    # Tiny dimple + subtle diagonal stone scuff (like MT 0x069 rows 11..12)
    "mid_chip_b": [
        "44444444",
        "44444444",
        "44544444",
        "44444444",
        "44444444",
        "44444554",
        "44445444",
        "44444444",
    ],
    # Small recessed pit with highlight (like MT 0x06A)
    "mid_chip_c": [
        "44444444",
        "44444444",
        "44444444",
        "44564444",
        "44434444",
        "44444444",
        "44444444",
        "44444444",
    ],
    # Sparse 1px pit (like MT 0x0DB/0x0EB)
    "mid_chip_d": [
        "44444444",
        "44444444",
        "44444444",
        "44445444",
        "44444444",
        "44444444",
        "44444444",
        "44444444",
    ],
    # umid bottom-half tiles (y=6 shadow '5', y=7 center slit '1')
    "umid1_plain": [
        "44444444",
        "44444444",
        "44444444",
        "44444444",
        "44444444",
        "44444444",
        "55555555",
        "11111111",
    ],
    "umid1_pit_a": [
        "44444444",
        "44444444",
        "44454444",
        "44444444",
        "44444444",
        "44444444",
        "55555555",
        "11111111",
    ],
    "umid1_chip_b": [
        "44444444",
        "44444444",
        "44444444",
        "44445544",
        "44444344",
        "44444444",
        "55555555",
        "11111111",
    ],
    # lmid top-half tiles (y=0 center slit '1', y=1 bright highlight '3')
    "lmid0_plain": [
        "11111111",
        "33333333",
        "44444444",
        "44444444",
        "44444444",
        "44444444",
        "44444444",
        "44444444",
    ],
    "lmid0_chip_a": [
        "11111111",
        "33333333",
        "44444444",
        "44444444",
        "44444444",
        "44444444",
        "44456444",
        "44443444",
    ],
    "lmid0_pit_b": [
        "11111111",
        "33333333",
        "44444444",
        "44444444",
        "44444544",
        "44444444",
        "45444444",
        "44444444",
    ],
}


def split_band_tiles(rows16: List[str]) -> Tuple[bytes, bytes]:
    assert len(rows16) == 8 and all(len(r) == 16 for r in rows16)
    left = [r[:8] for r in rows16]
    right = [r[8:] for r in rows16]
    return encode_4bpp_tile(left), encode_4bpp_tile(right)


def encode_4bpp_tile(rows: List[str]) -> bytes:
    assert len(rows) == 8
    out = bytearray()
    for row in rows:
        assert len(row) == 8
        for c in range(0, 8, 2):
            lo = int(row[c], 16)
            hi = int(row[c + 1], 16)
            out.append((hi << 4) | lo)
    return bytes(out)


def compress_lz77(data: bytes) -> bytes:
    """Standard GBA/NDS LZ77 (0x10) compressor."""
    n = len(data)
    out = bytearray([0x10, n & 0xFF, (n >> 8) & 0xFF, (n >> 16) & 0xFF])
    pos = 0
    while pos < n:
        flag_pos = len(out)
        out.append(0)
        flags = 0
        for bit in range(7, -1, -1):
            if pos >= n:
                break
            best_len = 0
            best_disp = 0
            max_len = min(18, n - pos)
            if max_len >= 3:
                start = max(0, pos - 4096)
                window = data[start:pos]
                # Fast search for longest match >= 3
                needle = data[pos : pos + 3]
                idx = window.rfind(needle)
                while idx != -1:
                    disp = (pos - (start + idx))
                    if disp >= 1:
                        ml = 3
                        while ml < max_len and data[start + idx + ml] == data[pos + ml]:
                            ml += 1
                        if ml > best_len:
                            best_len = ml
                            best_disp = disp
                            if best_len == max_len:
                                break
                    idx = window.rfind(needle, 0, idx)
            if best_len >= 3:
                flags |= 1 << bit
                d = best_disp - 1
                out.append((((best_len - 3) & 0xF) << 4) | ((d >> 8) & 0xF))
                out.append(d & 0xFF)
                pos += best_len
            else:
                out.append(data[pos])
                pos += 1
        out[flag_pos] = flags
    # Pad to 4-byte boundary for u32 array inclusion
    while len(out) % 4 != 0:
        out.append(0)
    return bytes(out)


def write_u32_inc(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    words = struct.unpack(f"<{len(data) // 4}I", data)
    lines = []
    for i in range(0, len(words), 8):
        chunk = words[i : i + 8]
        lines.append("    " + ", ".join(f"0x{w:08x}" for w in chunk) + ",")
    path.write_text("\n".join(lines) + "\n")


def write_u8_inc(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    lines = []
    for i in range(0, len(data), 16):
        chunk = data[i : i + 16]
        lines.append("    " + ", ".join(f"0x{b:02x}" for b in chunk) + ",")
    path.write_text("\n".join(lines) + "\n")


def expand_tileset(loader: ab.AssetLoader, ts_num: int) -> Tuple[int, int]:
    """
    Appends the 5 new 8x8 tiles to sTileset_<ts_num>_Gfx and 5 new metatiles to
    sTileset_<ts_num>_Tilemap in port/include/extracted/data/tilesets/.
    Returns (standing_base_mt, morph_mt).
    """
    gfx_sym = f"sTileset_{ts_num}_Gfx"
    tm_sym = f"sTileset_{ts_num}_Tilemap"

    gfx_orig_lz, _ = loader.load_bytes(gfx_sym, nds=False)
    gfx_orig = rg.decompress_lz77(gfx_orig_lz)
    assert len(gfx_orig) % 32 == 0
    base_tile_idx = (0x5800 + len(gfx_orig) - 0x4000) // 32  # relative to charblock 0x4000

    band_keys = ("top0", "top1", "morph0", "morph1")
    stone_keys = (
        "plain_mid",
        "mid_chip_a",
        "mid_chip_b",
        "mid_chip_c",
        "mid_chip_d",
        "umid1_plain",
        "umid1_pit_a",
        "umid1_chip_b",
        "lmid0_plain",
        "lmid0_chip_a",
        "lmid0_pit_b",
    )
    new_tile_list = []
    for k in band_keys:
        tl, tr = split_band_tiles(BAND_ART[k])
        new_tile_list.extend([tl, tr])
    stone_idx: Dict[str, int] = {}
    for k in stone_keys:
        stone_idx[k] = base_tile_idx + len(new_tile_list)
        new_tile_list.append(encode_4bpp_tile(STONE_TILES_8X8[k]))
    num_new_tiles = len(new_tile_list)
    new_tiles_bytes = b"".join(new_tile_list)
    gfx_new = gfx_orig + new_tiles_bytes
    assert 0x5800 + len(gfx_new) <= 0xC000, f"TS {ts_num} exceeds BG1/2 VRAM cap!"

    gfx_new_lz = compress_lz77(gfx_new)
    assert rg.decompress_lz77(gfx_new_lz) == gfx_new, f"LZ77 roundtrip failed for TS {ts_num}"

    tm_orig, _ = loader.load_bytes(tm_sym, nds=False)
    num_mt = (len(tm_orig) - 2) // 8
    header = tm_orig[:2]
    mt_body = tm_orig[2 : 2 + num_mt * 8]
    tail = tm_orig[2 + num_mt * 8 :]  # 2-byte alignment padding

    t_top0_l, t_top0_r = base_tile_idx + 0, base_tile_idx + 1
    t_top1_l, t_top1_r = base_tile_idx + 2, base_tile_idx + 3
    t_mrp0_l, t_mrp0_r = base_tile_idx + 4, base_tile_idx + 5
    t_mrp1_l, t_mrp1_r = base_tile_idx + 6, base_tile_idx + 7
    s = stone_idx

    def ent(tidx: int, hflip: int = 0, vflip: int = 0, bank: int = 15) -> int:
        return (bank << 12) | (vflip << 11) | (hflip << 10) | (tidx & 0x3FF)

    # 21 new metatiles:
    #   +0:       top
    #   +1:       umid_0
    #   +2:       lmid_0
    #   +3:       bot (vflip top)
    #   +4:       morph
    #   +5..+9:   umid_1..umid_5 (varied sparse stone blemishes + H-flips)
    #   +10..+14: lmid_1..lmid_5 (varied sparse stone blemishes + H-flips)
    #   +15..+20: mid3_0..mid3_5 (3-tall hatch middle: umid1 on top + lmid0 on bottom, 0 extra VRAM tiles)
    new_mts = [
        # +0: top
        (ent(t_top0_l), ent(t_top0_r), ent(t_top1_l), ent(t_top1_r)),
        # +1: umid_0
        (ent(s["mid_chip_a"]), ent(s["plain_mid"]), ent(s["umid1_plain"]), ent(s["umid1_pit_a"])),
        # +2: lmid_0
        (ent(s["lmid0_plain"]), ent(s["lmid0_chip_a"]), ent(s["mid_chip_d"]), ent(s["plain_mid"])),
        # +3: bot
        (ent(t_top1_l, 0, 1), ent(t_top1_r, 0, 1), ent(t_top0_l, 0, 1), ent(t_top0_r, 0, 1)),
        # +4: morph
        (ent(t_mrp0_l), ent(t_mrp0_r), ent(t_mrp1_l), ent(t_mrp1_r)),
        # +5: umid_1 (H-flip of umid_0)
        (ent(s["plain_mid"]), ent(s["mid_chip_a"], 1), ent(s["umid1_pit_a"], 1), ent(s["umid1_plain"])),
        # +6: umid_2 (hairline scuff + micro-chip)
        (ent(s["plain_mid"]), ent(s["mid_chip_b"]), ent(s["umid1_chip_b"]), ent(s["umid1_plain"])),
        # +7: umid_3 (H-flip of umid_2)
        (ent(s["mid_chip_b"], 1), ent(s["plain_mid"]), ent(s["umid1_plain"]), ent(s["umid1_chip_b"], 1)),
        # +8: umid_4 (ultra-clean with single recessed pit)
        (ent(s["mid_chip_c"]), ent(s["plain_mid"]), ent(s["umid1_plain"]), ent(s["umid1_plain"])),
        # +9: umid_5 (diagonal sparse pits)
        (ent(s["plain_mid"]), ent(s["mid_chip_d"]), ent(s["umid1_pit_a"]), ent(s["umid1_plain"])),
        # +10: lmid_1 (H-flip of lmid_0)
        (ent(s["lmid0_chip_a"], 1), ent(s["lmid0_plain"]), ent(s["plain_mid"]), ent(s["mid_chip_d"], 1)),
        # +11: lmid_2 (pit + subtle diagonal scuff)
        (ent(s["lmid0_pit_b"]), ent(s["lmid0_plain"]), ent(s["plain_mid"]), ent(s["mid_chip_b"])),
        # +12: lmid_3 (H-flip of lmid_2)
        (ent(s["lmid0_plain"]), ent(s["lmid0_pit_b"], 1), ent(s["mid_chip_b"], 1), ent(s["plain_mid"])),
        # +13: lmid_4 (ultra-clean with single recessed pit)
        (ent(s["lmid0_plain"]), ent(s["lmid0_plain"]), ent(s["mid_chip_c"]), ent(s["plain_mid"])),
        # +14: lmid_5 (balanced diagonal chips)
        (ent(s["lmid0_chip_a"]), ent(s["lmid0_plain"]), ent(s["plain_mid"]), ent(s["mid_chip_a"], 1)),
        # +15..+20: mid3_0..mid3_5 (3-tall hatch middle)
        (ent(s["umid1_plain"]), ent(s["umid1_pit_a"]), ent(s["lmid0_plain"]), ent(s["lmid0_chip_a"])),
        (ent(s["umid1_pit_a"], 1), ent(s["umid1_plain"]), ent(s["lmid0_chip_a"], 1), ent(s["lmid0_plain"])),
        (ent(s["umid1_chip_b"]), ent(s["umid1_plain"]), ent(s["lmid0_plain"]), ent(s["lmid0_pit_b"])),
        (ent(s["umid1_plain"]), ent(s["umid1_chip_b"], 1), ent(s["lmid0_pit_b"], 1), ent(s["lmid0_plain"])),
        (ent(s["umid1_plain"]), ent(s["umid1_plain"]), ent(s["lmid0_chip_a"]), ent(s["lmid0_plain"])),
        (ent(s["umid1_pit_a"]), ent(s["umid1_plain"]), ent(s["lmid0_plain"]), ent(s["lmid0_plain"])),
    ]
    new_mt_bytes = b"".join(struct.pack("<4H", *m) for m in new_mts)
    tm_new = header + mt_body + new_mt_bytes + tail
    assert len(tm_new) <= 2 + 1024 * 8 + 2

    _, gfx_rel, _ = loader.syms[gfx_sym]
    _, tm_rel, _ = loader.syms[tm_sym]
    write_u32_inc(ROOT / "port/include/extracted" / gfx_rel, gfx_new_lz)
    write_u8_inc(ROOT / "port/include/extracted" / tm_rel, tm_new)

    print(
        f"Expanded TS {ts_num}: +{num_new_tiles} tiles (idx 0x{base_tile_idx:03X}..0x{base_tile_idx+num_new_tiles-1:03X}, "
        f"LZ {len(gfx_orig_lz)} -> {len(gfx_new_lz)} bytes), "
        f"+{len(new_mts)} metatiles (0x{num_mt:03X}..0x{num_mt+len(new_mts)-1:03X})"
    )
    return num_mt, num_mt + 4


def patch_chozodia_rooms(loader: ab.AssetLoader, mt_map: Dict[int, Tuple[int, int]]) -> None:
    patch_path = ROOT / "port/tools/room_patches/chozodia.json"
    patches = json.loads(patch_path.read_text()) if patch_path.exists() else {}

    rooms = ab.parse_rooms()["chozodia"]
    void_mts = {0x010A, 0x0051, 0x005F}

    total_standing = 0
    total_tall3 = 0
    total_morph = 0
    touched_rooms = 0

    for rid, r in sorted(rooms.items()):
        ts = r["tileset"]
        if ts not in mt_map:
            continue
        room_key = f"chozodia_{rid}"
        if room_key == "chozodia_71":
            continue

        stand_base, morph_mt = mt_map[ts]
        raw, _ = loader.load_bytes(r["pBg1Data"], nds=False)
        w, h, g = rg.rle_decompress(raw)

        # Standing doorway metatile columns:
        # TS 52/57/58/59/60/74: Left=(0x0CB,0x0DB,0x0EB,0x0FB), Right=(0x0CA,0x0DA,0x0EA,0x0FA)
        # TS 66: Left=(0x0EB,0x0FB,0x10B,0x11B), Right=(0x0EA,0x0FA,0x10A,0x11A)
        if ts == 66:
            left_stand = (0x0EB, 0x0FB, 0x10B, 0x11B)
            right_stand = (0x0EA, 0x0FA, 0x10A, 0x11A)
            left_tall3 = (0x0ED, 0x0FD, 0x10D)
            right_tall3 = (0x0EC, 0x0FC, 0x10C)
            left_morph = None
            right_morph = None
        else:
            left_stand = (0x0CB, 0x0DB, 0x0EB, 0x0FB)
            right_stand = (0x0CA, 0x0DA, 0x0EA, 0x0FA)
            left_tall3 = (0x0C9, 0x0D9, 0x0E9)
            right_tall3 = (0x0C8, 0x0D8, 0x0E8)
            left_morph = 0x0F9
            right_morph = 0x0F8

        new_ops: Dict[Tuple[int, int], int] = {}

        umid_variants = [stand_base + 1] + [stand_base + i for i in range(5, 10)]
        lmid_variants = [stand_base + 2] + [stand_base + i for i in range(10, 15)]
        mid3_variants = [stand_base + i for i in range(15, 21)]

        def pick_stand_mt(tx: int, ty: int, dy: int) -> int:
            if dy == 1:
                hbyte = hashlib.md5(f"{room_key}:{tx}:{ty}".encode()).digest()[0]
                return umid_variants[hbyte % len(umid_variants)]
            if dy == 2:
                hbyte = hashlib.md5(f"{room_key}:{tx}:{ty}".encode()).digest()[0]
                return lmid_variants[hbyte % len(lmid_variants)]
            return stand_base + dy

        def pick_tall3_mt(tx: int, ty: int, dy: int) -> int:
            if dy == 0:
                return stand_base
            if dy == 1:
                hbyte = hashlib.md5(f"{room_key}:{tx}:{ty}".encode()).digest()[0]
                return mid3_variants[hbyte % len(mid3_variants)]
            return stand_base + 3

        # Scan for 4-tile standing hatches (both outer border and interior scroll-lock hatches!)
        for y in range(1, h - 4):
            for x in range(1, w - 1):
                col = (g[y * w + x], g[(y + 1) * w + x], g[(y + 2) * w + x], g[(y + 3) * w + x])
                if col == left_stand:
                    # Extend leftward into up to 2 adjacent void columns (x-1, x-2)
                    filled_any = False
                    for dx in (1, 2):
                        tx = x - dx
                        if tx < 0:
                            break
                        if all(g[(y + dy) * w + tx] in void_mts for dy in range(4)):
                            for dy in range(4):
                                new_ops[(tx, y + dy)] = pick_stand_mt(tx, y + dy, dy)
                            filled_any = True
                        else:
                            break
                    if filled_any:
                        total_standing += 1
                elif col == right_stand:
                    # Extend rightward into up to 2 adjacent void columns (x+1, x+2)
                    filled_any = False
                    for dx in (1, 2):
                        tx = x + dx
                        if tx >= w:
                            break
                        if all(g[(y + dy) * w + tx] in void_mts for dy in range(4)):
                            for dy in range(4):
                                new_ops[(tx, y + dy)] = pick_stand_mt(tx, y + dy, dy)
                            filled_any = True
                        else:
                            break
                    if filled_any:
                        total_standing += 1

        # Scan for 3-tile hatches (0x0C9/0x0D9/0x0E9 left, 0x0C8/0x0D8/0x0E8 right)
        if left_tall3 is not None:
            for y in range(1, h - 3):
                for x in range(1, w - 1):
                    col3 = (g[y * w + x], g[(y + 1) * w + x], g[(y + 2) * w + x])
                    if col3 == left_tall3:
                        filled_any = False
                        for dx in (1, 2):
                            tx = x - dx
                            if tx < 0:
                                break
                            if all(g[(y + dy) * w + tx] in void_mts for dy in range(3)):
                                for dy in range(3):
                                    new_ops[(tx, y + dy)] = pick_tall3_mt(tx, y + dy, dy)
                                filled_any = True
                            else:
                                break
                        if filled_any:
                            total_tall3 += 1
                    elif col3 == right_tall3:
                        filled_any = False
                        for dx in (1, 2):
                            tx = x + dx
                            if tx >= w:
                                break
                            if all(g[(y + dy) * w + tx] in void_mts for dy in range(3)):
                                for dy in range(3):
                                    new_ops[(tx, y + dy)] = pick_tall3_mt(tx, y + dy, dy)
                                filled_any = True
                            else:
                                break
                        if filled_any:
                            total_tall3 += 1

        # Scan for 1-tile Morph Ball hatches (0x0F9 left, 0x0F8 right)
        if left_morph is not None:
            for y in range(1, h - 1):
                for x in range(1, w - 1):
                    v = g[y * w + x]
                    if v == left_morph:
                        filled_any = False
                        for dx in (1, 2):
                            tx = x - dx
                            if tx < 0:
                                break
                            if g[y * w + tx] in void_mts:
                                new_ops[(tx, y)] = morph_mt
                                filled_any = True
                            else:
                                break
                        if filled_any:
                            total_morph += 1
                    elif v == right_morph:
                        filled_any = False
                        for dx in (1, 2):
                            tx = x + dx
                            if tx >= w:
                                break
                            if g[y * w + tx] in void_mts:
                                new_ops[(tx, y)] = morph_mt
                                filled_any = True
                            else:
                                break
                        if filled_any:
                            total_morph += 1

        if not new_ops:
            continue

        # Merge cleanly with any existing patches for this room
        room_entry = patches.setdefault(room_key, {"bg1": []})
        existing_ops = room_entry.setdefault("bg1", [])
        # Remove any previous ops at the exact same (x, y) so this script is idempotent
        existing_ops = [
            op for op in existing_ops
            if not ("x" in op and "y" in op and (op["x"], op["y"]) in new_ops)
        ]
        for (tx, ty), mt in sorted(new_ops.items()):
            existing_ops.append({"x": tx, "y": ty, "mt": f"0x{mt:04X}"})
        room_entry["bg1"] = existing_ops
        touched_rooms += 1

    # Write sorted JSON
    ordered = {k: patches[k] for k in sorted(patches.keys(), key=lambda s: int(s.split("_")[1]))}
    patch_path.write_text(json.dumps(ordered, indent=2) + "\n")
    print(
        f"Patched {touched_rooms} Chozodia rooms: {total_standing} standing hatches + "
        f"{total_tall3} 3-tall hatches + {total_morph} morph hatches extended -> {patch_path.relative_to(ROOT)}"
    )


def main():
    loader = ab.AssetLoader()
    mt52 = expand_tileset(loader, 52)
    mt74 = expand_tileset(loader, 74)
    mt66 = expand_tileset(loader, 66)

    mt_map = {
        52: mt52,
        57: mt52,
        58: mt52,
        59: mt52,
        60: mt52,
        74: mt74,
        66: mt66,
    }
    patch_chozodia_rooms(loader, mt_map)


if __name__ == "__main__":
    main()
