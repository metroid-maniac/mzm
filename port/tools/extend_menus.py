#!/usr/bin/env python3
"""
Extend menu background LZ77 tilemaps (.tt.inc) for the 256x192 NDS viewport
while keeping the original 240x160 GBA image centered (+8px L/R, +16px T/B).

All extended tilemaps are recorded in docs/VIEWPORT_256x192.md.
"""

import os
import struct

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
HFLIP = 0x0400
VFLIP = 0x0800


def decompress_lz77(data: bytes) -> bytes:
    assert data[0] == 0x10
    size = data[1] | (data[2] << 8) | (data[3] << 16)
    out = bytearray()
    pos = 4
    while len(out) < size and pos < len(data):
        flags = data[pos]
        pos += 1
        for bit in range(7, -1, -1):
            if len(out) >= size:
                break
            if flags & (1 << bit):
                b1, b2 = data[pos], data[pos + 1]
                pos += 2
                length = ((b1 >> 4) & 0xF) + 3
                disp = (((b1 & 0xF) << 8) | b2) + 1
                for _ in range(length):
                    out.append(out[-disp])
            else:
                out.append(data[pos])
                pos += 1
    assert len(out) == size
    return bytes(out)


def compress_lz77(data: bytes) -> bytes:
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
            max_disp = min(pos, 4096)
            max_len = min(18, n - pos)
            if max_len >= 3 and max_disp >= 2:
                window_start = pos - max_disp
                target = data[pos : pos + 3]
                idx = data.rfind(target, window_start, pos - 1)
                while idx != -1:
                    disp = pos - idx
                    if disp >= 2:
                        l = 3
                        while l < max_len and data[idx + l] == data[pos + l]:
                            l += 1
                        if l > best_len:
                            best_len = l
                            best_disp = disp
                            if best_len == max_len:
                                break
                    if idx == window_start:
                        break
                    idx = data.rfind(target, window_start, idx)
            if best_len >= 3:
                flags |= 1 << bit
                d = best_disp - 1
                out.append(((best_len - 3) << 4) | ((d >> 8) & 0xF))
                out.append(d & 0xFF)
                pos += best_len
            else:
                out.append(data[pos])
                pos += 1
        out[flag_pos] = flags
    while len(out) % 4 != 0:
        out.append(0)
    return bytes(out)


def load_tt(rel_path: str):
    p = os.path.join(ROOT, "data/menus", rel_path)
    dec = decompress_lz77(open(p, "rb").read())
    return list(struct.unpack(f"<{len(dec) // 2}H", dec))


def save_tt(rel_inc: str, tiles: list[int]) -> int:
    dec = struct.pack(f"<{len(tiles)}H", *tiles)
    comp = compress_lz77(dec)
    assert decompress_lz77(comp) == dec, f"LZ77 round-trip failed for {rel_inc}"
    u32s = struct.unpack(f"<{len(comp) // 4}I", comp)
    inc_path = os.path.join(ROOT, "port/include/extracted/data/menus", rel_inc)
    os.makedirs(os.path.dirname(inc_path), exist_ok=True)
    with open(inc_path, "w") as f:
        f.write(",".join(f"{v}u" for v in u32s))
    print(f"Wrote {rel_inc}: {len(u32s)} u32s ({len(comp)} bytes)")
    return len(u32s)


def extend_chozo_bg(t: list[int]) -> list[int]:
    """Extend 30x20 Chozo background (used by File Select and Erase SRAM) to full 32x32 margins."""
    t = list(t)
    # 1. Extend cols 30 (right 8px) and 31 (left 8px) for rows 0..19 via H-flip mirror of cols 29 and 0
    for r in range(20):
        t[r * 32 + 30] = t[r * 32 + 29] ^ HFLIP
        t[r * 32 + 31] = t[r * 32 + 0] ^ HFLIP
    # 2. Extend top 16px (rows 30..31 wrap above row 0):
    #    Repeat the left/right Chozo wall glyph pattern (cols 0..5) across the top margin
    #    so the Chozo forehead is not weirdly mirrored upward.
    for c in range(32):
        if c < 6 or c >= 24:
            t[31 * 32 + c] = t[0 * 32 + c] ^ VFLIP
            t[30 * 32 + c] = t[1 * 32 + c] ^ VFLIP
        else:
            src_c = c % 6
            t[31 * 32 + c] = t[0 * 32 + src_c] ^ VFLIP
            t[30 * 32 + c] = t[1 * 32 + src_c] ^ VFLIP
    # 3. Extend bottom 16px (rows 20..21 below row 19): V-flip mirror of rows 19..18
    for c in range(32):
        t[20 * 32 + c] = t[19 * 32 + c] ^ VFLIP
        t[21 * 32 + c] = t[18 * 32 + c] ^ VFLIP
    return t


def main():
    # 1. EU Language Select (language_select/background.tt.inc)
    # Replace 0x03FF border padding with solid black background tile at (0, 0).
    t = load_tt("language_select/background.tt")
    bg_tile = t[0]
    t = [bg_tile if x == 0x03FF else x for x in t]
    save_tt("language_select/background.tt.inc", t)

    # 2. Title Screen starfield (title_screen/space_background.tt.inc, 32x64)
    # Rows 0..44 populated in cols 0..29; rows 45..63 and cols 30..31 empty.
    t = load_tt("title_screen/space_background.tt")
    # Extend rows 62..63 (above row 0 at VOFS=0) by V-flipping rows 1..0
    for c in range(30):
        t[63 * 32 + c] = t[0 * 32 + c] ^ VFLIP
        t[62 * 32 + c] = t[1 * 32 + c] ^ VFLIP
    # Extend rows 45..46 (below row 44 at VOFS=200) by V-flipping rows 44..43
    for c in range(30):
        t[45 * 32 + c] = t[44 * 32 + c] ^ VFLIP
        t[46 * 32 + c] = t[43 * 32 + c] ^ VFLIP
    # Extend cols 30 (right 8px) and 31 (left 8px) across all populated rows (0..46 and 62..63)
    for r in list(range(47)) + [62, 63]:
        t[r * 32 + 30] = t[r * 32 + 29] ^ HFLIP
        t[r * 32 + 31] = t[r * 32 + 0] ^ HFLIP
    save_tt("title_screen/space_background.tt.inc", t)

    # 3. Game Over background (game_over/background.tt.inc, 32x32)
    # Rows 0..19 populated (full 32 cols); fill rows 20..31 with the pure black space tile
    # from the center of the scene (r10, c15) so rocks float naturally without reflection artifacts.
    t = load_tt("game_over/background.tt")
    space_tile = t[10 * 32 + 15]
    for r in range(20, 32):
        for c in range(32):
            t[r * 32 + c] = space_tile
    save_tt("game_over/background.tt.inc", t)

    # 4. File Select & Erase SRAM Chozo background
    t_fs = extend_chozo_bg(load_tt("file_select/chozo_background.tt"))
    save_tt("file_select/chozo_background.tt.inc", t_fs)

    t_es = extend_chozo_bg(load_tt("erase_sram/background.tt"))
    save_tt("erase_sram/background.tt.inc", t_es)

    # 5. Pause Screen World Map Overlay (pause_screen/world_map_overlay.tt.inc, 32x32)
    # Fill unpopulated cols 30..31 and rows 20..31 with solid frame tile 0x90D0.
    t_wm = load_tt("pause_screen/world_map_overlay.tt")
    for r in range(32):
        for c in range(32):
            if r >= 20 or c >= 30:
                t_wm[r * 32 + c] = 0x90D0
    save_tt("pause_screen/world_map_overlay.tt.inc", t_wm)


if __name__ == "__main__":
    main()
