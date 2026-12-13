#!/usr/bin/env python3
"""
Pack external 4bpp-palette-exact PNGs from port/assets/viewport_256x192/ into
the ROM's .inc data files:

  1. title_screen_bg3_256x392.png
     -> port/include/nds_title_bg_data.inc (LZ77 256x392 8bpp bitmap for NDS Mode 3 BG3,
        using only the original 4bpp palette indices in banks 8 and 12).
  2. file_select_chozo_256x192.png
     -> upstream/mzm/include/extracted/data/menus/file_select/chozo_background.{gfx.lz,tt}.inc
     -> upstream/mzm/include/extracted/data/menus/erase_sram/background.tt.inc
  3. chozo_hint_mural_256x192.png
     -> upstream/mzm/include/extracted/data/menus/pause_screen/chozo_hint_background.{gfx.lz,tt}.inc

Re-run this script after editing any PNG in port/assets/viewport_256x192/, then run `make`.
"""

import os
import struct
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
PNG_DIR = os.path.join(ROOT, "port/assets/viewport_256x192")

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


def write_u32_inc(path: str, payload: bytes) -> int:
    assert len(payload) % 4 == 0
    u32s = struct.unpack(f"<{len(payload) // 4}I", payload)
    with open(path, "w") as f:
        f.write(",".join(f"{v}u" for v in u32s))
    return len(u32s)


def load_pal(path: str):
    raw = open(path, "rb").read()
    p16 = struct.unpack(f"<{len(raw) // 2}H", raw)
    return [((c & 0x1F) << 3, ((c >> 5) & 0x1F) << 3, ((c >> 10) & 0x1F) << 3) for c in p16]


def load_png_as_indices(png_path: str, pal256, allowed_banks, transparent_idx=0):
    """Load an indexed ('P') or RGBA/RGB PNG into a 2D array of 8-bit palette indices.
    Pixels with alpha < 128 map to transparent_idx."""
    img = Image.open(png_path)
    w, h = img.size
    if img.mode == "P":
        raw = list(img.getdata())
        return [raw[y * w : (y + 1) * w] for y in range(h)]
    rgba = img.convert("RGBA")
    allowed = [(0, pal256[0])]
    for b in allowed_banks:
        for ci in range(1, 16):
            allowed.append((b * 16 + ci, pal256[b * 16 + ci]))
    grid = [[transparent_idx] * w for _ in range(h)]
    for y in range(h):
        for x in range(w):
            r, g, b, a = rgba.getpixel((x, y))
            if a < 128:
                grid[y][x] = transparent_idx
                continue
            best_i, best_d = transparent_idx, 10**9
            for pidx, (cr, cg, cb) in allowed:
                d = (r - cr) ** 2 + (g - cg) ** 2 + (b - cb) ** 2
                if d < best_d:
                    best_d, best_i = d, pidx
            grid[y][x] = best_i
    return grid


def tile_to_4bpp(indices64) -> bytes:
    out = bytearray(32)
    for py in range(8):
        for px_pair in range(4):
            lo = indices64[py * 8 + px_pair * 2] & 0xF
            hi = indices64[py * 8 + px_pair * 2 + 1] & 0xF
            out[py * 4 + px_pair] = lo | (hi << 4)
    return bytes(out)


def flip_rgb(rgb64, hf, vf):
    out = [None] * 64
    for y in range(8):
        sy = 7 - y if vf else y
        for x in range(8):
            sx = 7 - x if hf else x
            out[y * 8 + x] = rgb64[sy * 8 + sx]
    return out


def rgb_mse(a, b):
    s = 0
    for (r1, g1, b1), (r2, g2, b2) in zip(a, b):
        dr, dg, db = r1 - r2, g1 - g2, b1 - b2
        s += dr * dr + dg * dg + db * db
    return s


def cluster_tiles(tile_records, max_unique):
    unique = []
    mapping = {}
    for key, bank, indices, qrgb in tile_records:
        found = None
        for ui, (ub, uind, urgb, _) in enumerate(unique):
            if ub != bank:
                continue
            for hf, vf, fb in ((False, False, 0), (True, False, HFLIP), (False, True, VFLIP), (True, True, HFLIP | VFLIP)):
                if flip_rgb(urgb, hf, vf) == qrgb:
                    found = (ui, fb)
                    break
            if found is not None:
                break
        if found is not None:
            mapping[key] = found
            unique[found[0]][3].append((key, found[1]))
        else:
            ui = len(unique)
            unique.append([bank, indices, qrgb, [(key, 0)]])
            mapping[key] = (ui, 0)

    if len(unique) <= max_unique:
        return [(u[0], u[1], u[2]) for u in unique], mapping

    active = list(range(len(unique)))
    flips_cache = {
        ui: [
            (0, unique[ui][2]),
            (HFLIP, flip_rgb(unique[ui][2], True, False)),
            (VFLIP, flip_rgb(unique[ui][2], False, True)),
            (HFLIP | VFLIP, flip_rgb(unique[ui][2], True, True)),
        ]
        for ui in active
    }

    dist_map = {}
    for ia in range(len(active)):
        a = active[ia]
        for ib in range(ia + 1, len(active)):
            b = active[ib]
            if unique[a][0] != unique[b][0]:
                continue
            best_d, best_fb = 10**12, 0
            for fb, rg in flips_cache[b]:
                d = rgb_mse(unique[a][2], rg)
                if d < best_d:
                    best_d, best_fb = d, fb
            dist_map[(a, b)] = (best_d, best_fb)

    while len(active) > max_unique:
        (a, b), (_, fb) = min(dist_map.items(), key=lambda kv: kv[1][0])
        keep, drop = (b, a) if len(unique[b][3]) > len(unique[a][3]) else (a, b)
        for key, old_fb in unique[drop][3]:
            new_fb = old_fb ^ fb
            mapping[key] = (keep, new_fb)
            unique[keep][3].append((key, new_fb))
        unique[drop][3] = []
        active.remove(drop)
        dist_map = {k: v for k, v in dist_map.items() if drop not in k}

    remap = {old_i: new_i for new_i, old_i in enumerate(active)}
    return [(unique[i][0], unique[i][1], unique[i][2]) for i in active], {
        k: (remap[ui], fb) for k, (ui, fb) in mapping.items()
    }


def reconstruct_title_center_240x360(dat: str):
    tt = struct.unpack("<2048H", decompress_lz77(open(f"{dat}/space_background.tt", "rb").read()))
    gfx_top = decompress_lz77(open(f"{dat}/space_background.gfx.lz", "rb").read())
    gfx_dec = decompress_lz77(open(f"{dat}/space_background_decoration.gfx.lz", "rb").read())
    gfx_bot = decompress_lz77(open(f"{dat}/space_and_ground_background.gfx.lz", "rb").read())
    gfx1 = gfx_top + gfx_dec
    grid = [[0x81] * 240 for _ in range(360)]
    for ty in range(45):
        g = gfx1 if ty < 32 else gfx_bot
        for tx in range(30):
            e = tt[ty * 32 + tx]
            tid = e & 0x3FF
            hf = (e >> 10) & 1
            vf = (e >> 11) & 1
            bank = (e >> 12) & 0xF
            tile = g[tid * 32 : (tid + 1) * 32]
            for py in range(8):
                sy = (7 - py) if vf else py
                for px in range(8):
                    sx = (7 - px) if hf else px
                    b = tile[sy * 4 + (sx >> 1)]
                    ci = (b >> 4) if (sx & 1) else (b & 0xF)
                    grid[ty * 8 + py][tx * 8 + px] = (bank * 16 + ci) if ci else 0
    return grid


def pack_title_bitmap():
    print("=== Packing Title Screen NDS Mode 3 Bitmap (256x392) ===")
    dat = os.path.join(ROOT, "upstream/mzm/data/menus/title_screen")
    pal = load_pal(f"{dat}/palette.pal")
    borders_path = os.path.join(PNG_DIR, "title_screen_bg3_borders.png")
    if os.path.exists(borders_path):
        grid = load_png_as_indices(borders_path, pal, [8, 12], transparent_idx=0x81)
        center = reconstruct_title_center_240x360(dat)
        for y in range(360):
            grid[16 + y][8:248] = center[y]
    else:
        grid = load_png_as_indices(os.path.join(PNG_DIR, "title_screen_bg3_256x392.png"), pal, [8, 12], transparent_idx=0x81)
    assert len(grid) == 392 and len(grid[0]) == 256

    # Straight row order: y=0..391, x=0..255 (loaded directly to 512x512 bitmap at y=0..391, x=0..255)
    raw = bytearray(256 * 392)
    for y in range(392):
        raw[y * 256 : (y + 1) * 256] = bytes(grid[y])

    comp = compress_lz77(bytes(raw))
    assert decompress_lz77(comp) == bytes(raw)
    out_inc = os.path.join(ROOT, "port/include/nds_title_bg_data.inc")
    n = write_u32_inc(out_inc, comp)
    print(f"  Wrote port/include/nds_title_bg_data.inc: {n} u32s ({len(comp)} bytes)")


def pack_tiled_256x192(png_name, dat_dir, inc_dir, tt_name, gfx_name, pal_path, pal_offset, bank, free_slots, extra_tt_inc=None):
    tt = list(struct.unpack("<1024H", decompress_lz77(open(f"{dat_dir}/{tt_name}", "rb").read())))
    gfx = bytearray(decompress_lz77(open(f"{dat_dir}/{gfx_name}", "rb").read()))
    pal_raw = load_pal(pal_path)
    pal256 = [(0, 0, 0)] * 256
    if pal_offset == 0:
        for i, c in enumerate(pal_raw[:256]):
            pal256[i] = c
    else:
        pal256[0] = pal_raw[0]
        for i, c in enumerate(pal_raw[:16]):
            pal256[pal_offset * 16 + i] = c

    borders_path = os.path.join(PNG_DIR, png_name.replace("_256x192.png", "_borders.png"))
    src_path = borders_path if os.path.exists(borders_path) else os.path.join(PNG_DIR, png_name)
    grid = load_png_as_indices(src_path, pal256, [bank])
    assert len(grid) == 192 and len(grid[0]) == 256

    records = []
    for sy in range(24):
        for sx in range(32):
            if 1 <= sx <= 30 and 2 <= sy <= 21:
                continue
            tm_x = (sx - 1) % 32
            tm_y = (sy - 2) % 32
            indices = []
            qrgb = []
            for py in range(8):
                for px in range(8):
                    pidx = grid[sy * 8 + py][sx * 8 + px]
                    ci = 0 if pidx == 0 else (pidx & 0xF)
                    indices.append(ci)
                    qrgb.append(pal256[0] if ci == 0 else pal256[bank * 16 + ci])
            records.append(((tm_x, tm_y), bank, indices, qrgb))

    unique, mapping = cluster_tiles(records, len(free_slots))
    print(f"  {png_name}: {len(records)} margin tiles -> {len(unique)}/{len(free_slots)} unique tiles")

    max_slot = max(free_slots[: len(unique)])
    if (max_slot + 1) * 32 > len(gfx):
        gfx.extend(b"\x00" * ((max_slot + 1) * 32 - len(gfx)))

    for ui, (_, indices, _) in enumerate(unique):
        tid = free_slots[ui]
        gfx[tid * 32 : (tid + 1) * 32] = tile_to_4bpp(indices)

    for (tm_x, tm_y), (ui, fb) in mapping.items():
        tt[tm_y * 32 + tm_x] = (bank << 12) | fb | free_slots[ui]

    # Clear unused rows 22..29 for Chozo Hint so no out-of-bounds IDs remain
    if pal_offset == 5:
        for r in range(22, 30):
            for c in range(32):
                tt[r * 32 + c] = bank << 12

    gfx_comp = compress_lz77(bytes(gfx))
    assert decompress_lz77(gfx_comp) == bytes(gfx)
    n_gfx = write_u32_inc(f"{inc_dir}/{gfx_name}.inc", gfx_comp)

    tt_bytes = struct.pack("<1024H", *tt)
    tt_comp = compress_lz77(tt_bytes)
    assert decompress_lz77(tt_comp) == tt_bytes
    n_tt = write_u32_inc(f"{inc_dir}/{tt_name}.inc", tt_comp)
    if extra_tt_inc:
        write_u32_inc(extra_tt_inc, tt_comp)
    print(f"  Wrote {gfx_name}.inc ({n_gfx} u32s) and {tt_name}.inc ({n_tt} u32s)")


def main():
    pack_title_bitmap()

    # File Select & Erase SRAM
    dat_fs = os.path.join(ROOT, "upstream/mzm/data/menus/file_select")
    inc_fs = os.path.join(ROOT, "upstream/mzm/include/extracted/data/menus/file_select")
    inc_es = os.path.join(ROOT, "upstream/mzm/include/extracted/data/menus/erase_sram")
    tt_fs = struct.unpack("<1024H", decompress_lz77(open(f"{dat_fs}/chozo_background.tt", "rb").read()))
    used_fs = set(tt_fs[r * 32 + c] & 0x3FF for r in range(20) for c in range(30))
    free_fs = sorted(set(range(640)) - used_fs) + list(range(640, 704))
    print("=== Packing File Select & Erase SRAM Chozo Background ===")
    pack_tiled_256x192(
        "file_select_chozo_256x192.png",
        dat_fs,
        inc_fs,
        "chozo_background.tt",
        "chozo_background.gfx.lz",
        f"{dat_fs}/palette.pal",
        0,
        4,
        free_fs,
        extra_tt_inc=f"{inc_es}/background.tt.inc",
    )

    # Chozo Hint Mural
    dat_ch = os.path.join(ROOT, "upstream/mzm/data/menus/pause_screen")
    inc_ch = os.path.join(ROOT, "upstream/mzm/include/extracted/data/menus/pause_screen")
    print("=== Packing Chozo Statue Hint Mural ===")
    pack_tiled_256x192(
        "chozo_hint_mural_256x192.png",
        dat_ch,
        inc_ch,
        "chozo_hint_background.tt",
        "chozo_hint_background.gfx.lz",
        f"{dat_ch}/3fcef0.pal",
        5,
        5,
        list(range(640, 1024)),
    )


if __name__ == "__main__":
    main()
