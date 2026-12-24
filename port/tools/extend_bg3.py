#!/usr/bin/env python3
"""
Extend gameplay BG3 LZ77 tilemaps that have unpopulated (0x03FF) or wrong-palette
border tiles outside the original 240x160 GBA viewport for the 256x192 NDS viewport.

All extended assets are recorded in docs/VIEWPORT_256x192.md.
"""

import os
import struct

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


def decompress_lz77(data: bytes) -> bytes:
    assert data[0] == 0x10, f"Expected LZ77 magic 0x10, got 0x{data[0]:02x}"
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
    """Standard GBA/NDS LZ77 (type 0x10) compressor with min disp=2 for VRAM safety."""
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
            # GBA/NDS VRAM-safe LZ77 requires disp >= 2 (offset >= 1)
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
    # Pad to 4-byte alignment
    while len(out) % 4 != 0:
        out.append(0)
    return bytes(out)


def write_inc(inc_path: str, payload: bytes) -> None:
    text = ",".join(f"{b}u" for b in payload)
    with open(inc_path, "w") as f:
        f.write(text)


def load_bg3(rel_bin: str):
    bin_path = os.path.join(ROOT, "data/rooms", rel_bin)
    raw = open(bin_path, "rb").read()
    hdr = raw[:4]
    dec = decompress_lz77(raw[4:])
    tiles = list(struct.unpack(f"<{len(dec) // 2}H", dec))
    return hdr, tiles


def save_bg3(rel_inc: str, hdr: bytes, tiles: list[int]) -> int:
    dec = struct.pack(f"<{len(tiles)}H", *tiles)
    comp = compress_lz77(dec)
    assert decompress_lz77(comp) == dec, "LZ77 round-trip verification failed!"
    payload = hdr + comp
    inc_path = os.path.join(ROOT, "port/include/extracted/data/rooms", rel_inc)
    os.makedirs(os.path.dirname(inc_path), exist_ok=True)
    write_inc(inc_path, payload)
    print(f"Wrote {rel_inc}: {len(payload)} bytes")
    return len(payload)


def main():
    # 1. chozodia/5_bg3.rle.inc (Ruins Test BG3)
    # Fill unpopulated 0x03FF border rows (20..31) and cols (30..31) with 0xE344
    # matching the solid background fill in rows 0..1 and 18..19.
    hdr, t = load_bg3("chozodia/5_bg3.rle")
    for r in range(32):
        for c in range(32):
            if t[r * 32 + c] == 0x03FF:
                t[r * 32 + c] = 0xE344
    save_bg3("chozodia/5_bg3.rle.inc", hdr, t)

    # 2. crateria/crateria_bg3_4.gfx.inc (Crateria ruins 8-row repeating BG3)
    # Extend rows 20..23 by continuing rows 12..15, and rows 24..31 by repeating
    # rows 0..7 (preserving top palette 9 on rows 28..31 above row 0).
    hdr, t = load_bg3("crateria/crateria_bg3_4.gfx")
    for r in range(20, 24):
        src_r = r - 8  # 12..15
        t[r * 32 : (r + 1) * 32] = t[src_r * 32 : (src_r + 1) * 32]
    for r in range(24, 32):
        src_r = r - 24  # 0..7
        row = list(t[src_r * 32 : (src_r + 1) * 32])
        if r >= 28:
            # Match top-of-screen palette 9 (from row 0) so rows 30..31 blend into row 0
            for c in range(32):
                pal0 = t[0 * 32 + c] & 0xF000
                row[c] = (row[c] & 0x0FFF) | pal0
        t[r * 32 : (r + 1) * 32] = row
    save_bg3("crateria/crateria_bg3_4.gfx.inc", hdr, t)

    # 2b. crateria/crateria_bg3_3.gfx.inc (Crateria / Chozo Ruins tall rooms 8, 16, 17 32x64 BG3)
    # Rows 0..1 contained unused bright-cyan placeholder tiles (0xA2FF/0xA31A) and rows 62..63
    # contained dark brown underground fill (0xF29D), all exposed at the top of the 256x192 NDS
    # viewport when BG3 VOFS wraps by -16px. Fill rows 0..1 and 62..63 with row 2's darkest sky (0xA336).
    hdr3, t3 = load_bg3("crateria/crateria_bg3_3.gfx")
    for r in (0, 1, 62, 63):
        sb, lr = divmod(r, 32)
        for c in range(32):
            t3[sb * 1024 + lr * 32 + c] = 0xA336
    save_bg3("crateria/crateria_bg3_3.gfx.inc", hdr3, t3)

    # 3. save_room_bg3.rle.inc (Save Room BG3)
    # Fix cols 30..31 which had palette 0 (0x025F) instead of palette 0xF checkerboard (0xF25F/0xF3D7).
    hdr, t = load_bg3("save_room_bg3.rle")
    for r in range(32):
        for c in (30, 31):
            # Mirror the exact 2-column checkerboard pattern from cols 0..1
            t[r * 32 + c] = t[r * 32 + (c - 30)]
    save_bg3("save_room_bg3.rle.inc", hdr, t)

    # 4. norfair/norfair_bg3_5.gfx.inc (Norfair lava ruins 64x32 BG3)
    # Rows 0..19 match norfair_bg3_6 rows 37..56 (repeated across both 32-col screenblocks).
    # Rows 27..31 were solid black (0xD313), abruptly cutting off the red pillars at row 0.
    # Fill rows 27..31 with norfair_bg3_6 rows 32..36 (repeated across both screenblocks)
    # so the repeating 7-row pillar tier continues seamlessly above row 0.
    _, t6_orig = load_bg3("norfair/norfair_bg3_6.gfx")
    hdr5, t5 = load_bg3("norfair/norfair_bg3_5.gfx")
    for r in range(27, 32):
        src_r = r + 5  # 32..36 in norfair_bg3_6 (SB1 rows 0..4)
        src_sb = src_r // 32
        src_row = t6_orig[src_sb * 1024 + (src_r % 32) * 32 : src_sb * 1024 + (src_r % 32 + 1) * 32]
        for sb in (0, 1):
            t5[sb * 1024 + r * 32 : sb * 1024 + (r + 1) * 32] = src_row
    save_bg3("norfair/norfair_bg3_5.gfx.inc", hdr5, t5)

    # 5. norfair/norfair_bg3_6.gfx.inc (Norfair lava ruins 32x64 BG3)
    # Rows 0..1 were solid black (0xD313) and rows 57..63 were solid orange lava (0xD34E),
    # causing bright orange lava to wrap onto the top of the screen above row 0.
    # Continue the exact 7-row repeating pillar tier upward from rows 2..8 (shifted right by 1 tile)
    # into rows 59..63 and 0..1.
    hdr6, t6 = load_bg3("norfair/norfair_bg3_6.gfx")
    tier0 = [t6[r * 32 : (r + 1) * 32] for r in range(2, 9)]
    target_rows = [59, 60, 61, 62, 63, 0, 1]
    for i, dst_r in enumerate(target_rows):
        shifted = [tier0[i][(c - 1) % 32] for c in range(32)]
        dst_sb = dst_r // 32
        t6[dst_sb * 1024 + (dst_r % 32) * 32 : dst_sb * 1024 + (dst_r % 32 + 1) * 32] = shifted
    save_bg3("norfair/norfair_bg3_6.gfx.inc", hdr6, t6)

    # 6. norfair/norfair_bg3_7.gfx.inc (Norfair purple organic cavern 64x32 BG3)
    # Rows 20..31 contained stray bubble clusters that got cut off at row 21 (bottom) and
    # floated above the purple ceiling arch at row 30 (top). Clear rows 20..31 to solid black (0x82E9).
    hdr7, t7 = load_bg3("norfair/norfair_bg3_7.gfx")
    for sb in (0, 1):
        for r in range(20, 32):
            for c in range(32):
                t7[sb * 1024 + r * 32 + c] = 0x82E9
    save_bg3("norfair/norfair_bg3_7.gfx.inc", hdr7, t7)

    # 7. chozodia/chozodia_bg3_10.gfx.inc (Chozodia outdoor canyon 32x32 BG3, 8 rooms)
    # Rows 30..31 contained dark brown ground (0xA31F) wrapping directly onto the top of
    # the purple sky above row 0 (0xC303) when NDS shifts BG3 VOFS by -16px.
    # Fill rows 30..31 with row 0's sky tile (0xC303).
    hdr_c10, t_c10 = load_bg3("chozodia/chozodia_bg3_10.gfx")
    for r in (30, 31):
        for c in range(32):
            t_c10[r * 32 + c] = 0xC303
    save_bg3("chozodia/chozodia_bg3_10.gfx.inc", hdr_c10, t_c10)

    # 8. crateria/crateria_bg3_0.gfx.inc (Crateria outdoor night sky 32x64 BG3, 4 rooms)
    # Rows 62..63 contained dark brown ground (0x631F) wrapping directly onto the top of
    # the dark purple night sky above row 0 (0x72D7) when NDS shifts BG3 VOFS by -16px.
    # Fill rows 62..63 with row 0's night sky tile (0x72D7).
    hdr_cr0, t_cr0 = load_bg3("crateria/crateria_bg3_0.gfx")
    for r in (62, 63):
        sb, lr = divmod(r, 32)
        for c in range(32):
            t_cr0[sb * 1024 + lr * 32 + c] = 0x72D7
    save_bg3("crateria/crateria_bg3_0.gfx.inc", hdr_cr0, t_cr0)

    # 9. chozodia/chozodia_bg3_9.gfx.inc (Chozodia outdoor yellow-olive sky 32x64 BG3, 5 rooms)
    # Rows 62..63 contained olive ground (0xA31F) wrapping directly onto the top of
    # the sky above row 0 (0xB2D7) when NDS shifts BG3 VOFS by -16px.
    # Fill rows 62..63 with row 0's sky tile (0xB2D7).
    hdr_c9, t_c9 = load_bg3("chozodia/chozodia_bg3_9.gfx")
    for r in (62, 63):
        sb, lr = divmod(r, 32)
        for c in range(32):
            t_c9[sb * 1024 + lr * 32 + c] = 0xB2D7
    save_bg3("chozodia/chozodia_bg3_9.gfx.inc", hdr_c9, t_c9)

    # 10. crateria/crateria_bg3_2.gfx.inc (Crateria cavern floor 64x32 BG3, crateria:2)
    # Row 19 is light blue-grey ground (0x63D5/0x67D5) while rows 20..21 were solid black
    # (0x02EC), abruptly cutting off the floor at row 20. Extend row 19 into rows 20..21
    # across both screenblocks (keeping rows 30..31 black to match row 0).
    hdr_cr2, t_cr2 = load_bg3("crateria/crateria_bg3_2.gfx")
    for sb in (0, 1):
        row19 = t_cr2[sb * 1024 + 19 * 32 : sb * 1024 + 20 * 32]
        for r in (20, 21):
            t_cr2[sb * 1024 + r * 32 : sb * 1024 + (r + 1) * 32] = row19
    save_bg3("crateria/crateria_bg3_2.gfx.inc", hdr_cr2, t_cr2)

    # 11. brinstar/map_room.rle.inc (Map Room 32x32 BG3, 4 rooms)
    # Fill unpopulated 0x03FF border rows (20..31) and cols (30..31) with 0xF344
    # matching the solid black background fill in rows 0..1 and 18..19.
    hdr_mr, t_mr = load_bg3("brinstar/map_room.rle")
    for r in range(32):
        for c in range(32):
            if t_mr[r * 32 + c] == 0x03FF:
                t_mr[r * 32 + c] = 0xF344
    save_bg3("brinstar/map_room.rle.inc", hdr_mr, t_mr)

    # 12. ridley/ridley_bg3_5.gfx.inc (Ridley repeating wall BG3)
    # Extend SB0 rows 29..31 from rows 27..28 so top-of-screen wrap continues seamlessly.
    hdr_r5, t_r5 = load_bg3("ridley/ridley_bg3_5.gfx")
    t_r5[29 * 32 : 30 * 32] = t_r5[27 * 32 : 28 * 32]
    t_r5[30 * 32 : 31 * 32] = t_r5[28 * 32 : 29 * 32]
    t_r5[31 * 32 : 32 * 32] = t_r5[27 * 32 : 28 * 32]
    save_bg3("ridley/ridley_bg3_5.gfx.inc", hdr_r5, t_r5)


if __name__ == "__main__":
    main()
