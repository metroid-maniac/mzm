#!/usr/bin/env python3
"""
Generate phase-1 lower-column tiles for the standard and Chozodia Save Platform
sprite sheets so the lower column below the pedestal keeps its bevelled outer
metal strut static while scrolling its inner ribbed hose in exact 1px sync with
the pedestal's Opening/Closing animation (0x208/0x20c -> phase 0 at 0x28e;
0x248/0x24c -> phase 1 at 0x298 standard / 0x286 Chozodia).

All newly generated tiles are recorded in docs/VIEWPORT_256x192.md.
"""

import os
import struct

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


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


def get_block(gfx: bytes, base: int, w: int, h: int):
    grid = [[0] * w for _ in range(h)]
    for py in range(h):
        ty, ry = py // 8, py % 8
        for px in range(w):
            tx, rx = px // 8, px % 8
            t = base + ty * 32 + tx
            b = gfx[t * 32 + ry * 4 + rx // 2]
            grid[py][px] = (b >> 4) if (rx & 1) else (b & 0xF)
    return grid


def put_block(gfx: bytearray, base: int, grid):
    h = len(grid)
    w = len(grid[0])
    for py in range(h):
        ty, ry = py // 8, py % 8
        for tx in range(w // 8):
            t = base + ty * 32 + tx
            for rx_pair in range(4):
                lo = grid[py][tx * 8 + rx_pair * 2] & 0xF
                hi = grid[py][tx * 8 + rx_pair * 2 + 1] & 0xF
                gfx[t * 32 + ry * 4 + rx_pair] = lo | (hi << 4)


def process_sheet(bin_rel: str, inc_rel: str, dst_base: int):
    bin_path = os.path.join(ROOT, "data/sprites", bin_rel)
    inc_path = os.path.join(ROOT, "port/include/extracted/data/sprites", inc_rel)
    os.makedirs(os.path.dirname(inc_path), exist_ok=True)

    gfx = bytearray(decompress_lz77(open(bin_path, "rb").read()))
    col8e = get_block(gfx, 0x8E, 32, 32)

    # Build 32x16 phase-1 lower column:
    # - cols 0..8: static bevelled outer metal strut & dark outline from 0x8e[0..15]
    # - cols 9..15: inner ribbed hose shifted +1px down (0x8e[1..16])
    # - cols 16..31: static center ribbed shaft from 0x8e[0..15]
    phase1 = [[0] * 32 for _ in range(16)]
    for y in range(16):
        phase1[y][0:9] = col8e[y][0:9]
        phase1[y][9:16] = col8e[y + 1][9:16]
        phase1[y][16:32] = col8e[y][16:32]

    put_block(gfx, dst_base, phase1)

    comp = compress_lz77(bytes(gfx))
    assert decompress_lz77(comp) == bytes(gfx), "LZ77 round-trip verification failed!"
    u32s = struct.unpack(f"<{len(comp) // 4}I", comp)
    with open(inc_path, "w") as f:
        f.write(",".join(f"{v}u" for v in u32s))
    print(f"Wrote {inc_rel}: {len(u32s)} u32s ({len(comp)} bytes), phase-1 tile base 0x{dst_base:02x}")


def main():
    process_sheet("save_platform.gfx.lz", "save_platform.gfx.lz.inc", 0x98)
    process_sheet("save_platform_chozodia.gfx.lz", "save_platform_chozodia.gfx.lz.inc", 0x86)


if __name__ == "__main__":
    main()
